// SPDX-License-Identifier: GPL-3.0-or-later
// Tools of plugins (plugin API: "Tools").
#include "Host.h"

#include <zen/tools/Tool.h>

#include <QByteArray>

namespace zen::plugins::host {

namespace {

thread_local int g_toolCallbacks = 0;

tools::ToolContext* ctxOf(zen_tool_context* c) { return reinterpret_cast<tools::ToolContext*>(c); }
zen_tool_context* cOf(tools::ToolContext& c) { return reinterpret_cast<zen_tool_context*>(&c); }

uint32_t modifiersOf(const tools::Modifiers& m) {
    return (m.shift ? uint32_t(ZEN_MODIFIER_SHIFT) : 0u) | (m.ctrl ? uint32_t(ZEN_MODIFIER_CTRL) : 0u) |
           (m.alt ? uint32_t(ZEN_MODIFIER_ALT) : 0u);
}

/// Counts the callbacks of tools that are running (see insideToolCallback).
struct InCallback {
    InCallback() { ++g_toolCallbacks; }
    ~InCallback() { --g_toolCallbacks; }
    InCallback(const InCallback&) = delete;
    InCallback& operator=(const InCallback&) = delete;
};

std::optional<tools::ToolOption> optionOf(zen_tool_option option) {
    switch (option) {
    case ZEN_TOOL_OPTION_BRUSH_WIDTH: return tools::ToolOption::BrushWidth;
    case ZEN_TOOL_OPTION_HARDNESS: return tools::ToolOption::Hardness;
    case ZEN_TOOL_OPTION_ANTIALIAS: return tools::ToolOption::Antialias;
    case ZEN_TOOL_OPTION_BLEND: return tools::ToolOption::Blend;
    case ZEN_TOOL_OPTION_TOLERANCE: return tools::ToolOption::Tolerance;
    case ZEN_TOOL_OPTION_FLOOD_MODE: return tools::ToolOption::FloodMode;
    case ZEN_TOOL_OPTION_SAMPLING: return tools::ToolOption::Sampling;
    case ZEN_TOOL_OPTION_SELECTION_MODE: return tools::ToolOption::SelectionMode;
    case ZEN_TOOL_OPTION_PRESSURE: return tools::ToolOption::Pressure;
    }
    return std::nullopt;
}

class PluginTool final : public tools::Tool {
public:
    PluginTool(tools::ToolInfo info, const zen_tool_desc& desc) : m_info(std::move(info)), m_desc(desc) {}

    [[nodiscard]] tools::ToolInfo info() const override { return m_info; }
    void activate(tools::ToolContext& ctx) override { call(m_desc.activate, ctx); }
    void deactivate(tools::ToolContext& ctx) override { call(m_desc.deactivate, ctx); }
    void pointerDown(tools::ToolContext& ctx, const tools::PointerEvent& e) override { pointer(m_desc.pointer_down, ctx, e); }
    void pointerMove(tools::ToolContext& ctx, const tools::PointerEvent& e) override { pointer(m_desc.pointer_move, ctx, e); }
    void pointerUp(tools::ToolContext& ctx, const tools::PointerEvent& e) override { pointer(m_desc.pointer_up, ctx, e); }
    bool commit(tools::ToolContext& ctx) override {
        call(m_desc.commit, ctx);
        return true;
    }
    void cancel(tools::ToolContext& ctx) override { call(m_desc.cancel, ctx); }
    bool keyInput(tools::ToolContext& ctx, const tools::KeyInput& key) override {
        if (!m_desc.key) {
            return false;
        }
        const QByteArray text = QString::fromStdU32String(key.text).toUtf8();
        zen_key_event event{};
        event.size = sizeof(zen_key_event);
        event.key = static_cast<zen_key>(key.key); // same order as tools::KeyInput::Key
        event.text = text.constData();
        event.modifiers = modifiersOf(key.modifiers);
        InCallback guard;
        return m_desc.key(m_desc.user, cOf(ctx), &event) != 0;
    }

private:
    void call(zen_tool_fn fn, tools::ToolContext& ctx) const {
        if (fn) {
            InCallback guard;
            fn(m_desc.user, cOf(ctx));
        }
    }
    void pointer(zen_tool_pointer_fn fn, tools::ToolContext& ctx, const tools::PointerEvent& e) const {
        if (!fn) {
            return;
        }
        zen_pointer_event event{};
        event.size = sizeof(zen_pointer_event);
        event.x = e.docX;
        event.y = e.docY;
        event.button = static_cast<zen_pointer_button>(e.button); // same order as tools::PointerButton
        event.modifiers = modifiersOf(e.modifiers);
        event.pressure = e.pressure;
        InCallback guard;
        fn(m_desc.user, cOf(ctx), &event);
    }

    tools::ToolInfo m_info;
    zen_tool_desc m_desc;
};

int32_t registerTool(zen_plugin* plugin, const zen_tool_desc* source) {
    if (!canRegister(plugin, "zen_register_tool")) {
        return -1;
    }
    zen_tool_desc desc;
    if (!copyDesc(plugin, source, ZEN_SIZE_UP_TO(zen_tool_desc, user), &desc, "zen_register_tool")) {
        return -1;
    }
    if (!desc.id || !*desc.id || !desc.name || !*desc.name || !desc.icon || !*desc.icon) {
        warn(plugin, QStringLiteral("zen_register_tool: id, name and icon are required"));
        return -1;
    }
    tools::ToolInfo info;
    info.id = contributionId(QString::fromUtf8(plugin->id), fromC(desc.id)).toStdString();
    for (const auto& existing : plugin->pending->tools) {
        if (existing->info().id == info.id) {
            warn(plugin, QStringLiteral("zen_register_tool: the ID %1 is used twice").arg(fromC(desc.id)));
            return -1;
        }
    }
    info.inventoryId = info.id;
    info.name = desc.name;
    info.iconName = iconPath(plugin, desc.icon).toStdString();
    const char key = desc.shortcut_key;
    info.shortcutKey = (key >= 'a' && key <= 'z') ? char(key - 'a' + 'A') : ((key >= 'A' && key <= 'Z') ? key : 0);
    info.statusHint = desc.status_hint ? desc.status_hint : "";
    for (uint32_t i = 0; desc.options && i < desc.option_count && i < 32; ++i) {
        if (const auto option = optionOf(desc.options[i])) {
            info.options.push_back(*option);
        }
    }
    desc.options = nullptr; // not kept: the plugin's array may be temporary
    plugin->pending->tools.push_back(std::make_unique<PluginTool>(std::move(info), desc));
    return 0;
}

zen_document* toolDocument(zen_tool_context* c) { return c ? reinterpret_cast<zen_document*>(ctxOf(c)->document()) : nullptr; }
double toolScale(zen_tool_context* c) { return c ? ctxOf(c)->scale() : 1.0; }

void setCursor(zen_tool_context* c, zen_cursor cursor) {
    if (!c) {
        return;
    }
    using S = tools::CursorShape;
    static const S shapes[] = {S::Arrow, S::Crosshair, S::Move, S::OpenHand, S::ClosedHand, S::Text, S::SizeHor, S::SizeVer};
    ctxOf(c)->setCursor(cursor >= 0 && cursor <= ZEN_CURSOR_SIZE_VERTICAL ? shapes[cursor] : S::Arrow);
}

void setOverlayRect(zen_tool_context* c, double x, double y, double width, double height) {
    if (c) {
        ctxOf(c)->setOverlayRect(width > 0 && height > 0 ? std::optional<tools::RectF>(tools::RectF{x, y, width, height})
                                                         : std::nullopt);
    }
}

void setOverlayPoints(zen_tool_context* c, const zen_point* points, uint32_t count, int32_t connect) {
    if (!c) {
        return;
    }
    if (!points || count == 0) {
        ctxOf(c)->setOverlayHandles(std::nullopt);
        return;
    }
    tools::OverlayHandles handles;
    for (uint32_t i = 0; i < count && i < 4096; ++i) {
        handles.points.push_back({points[i].x, points[i].y});
    }
    handles.connect = connect != 0;
    ctxOf(c)->setOverlayHandles(std::move(handles));
}

double toolSetting(zen_tool_context* c, zen_tool_option option) {
    if (!c) {
        return 0;
    }
    const tools::ToolSettings& s = ctxOf(c)->settings();
    switch (option) {
    case ZEN_TOOL_OPTION_BRUSH_WIDTH: return s.brushWidth;
    case ZEN_TOOL_OPTION_HARDNESS: return s.hardness;
    case ZEN_TOOL_OPTION_ANTIALIAS: return s.antialias ? 1 : 0;
    case ZEN_TOOL_OPTION_BLEND: return s.blend == core::PaintBlend::Overwrite ? -1 : double(s.blendMode);
    case ZEN_TOOL_OPTION_TOLERANCE: return s.tolerance;
    case ZEN_TOOL_OPTION_FLOOD_MODE: return double(s.floodMode);
    case ZEN_TOOL_OPTION_SAMPLING: return double(s.sampling);
    case ZEN_TOOL_OPTION_SELECTION_MODE: return double(s.selectionMode);
    case ZEN_TOOL_OPTION_PRESSURE: return s.pressure ? 1 : 0;
    }
    return 0;
}

/// Gives Zenolith's registry a tool a plugin owns.
class Borrowed final : public tools::Tool {
public:
    explicit Borrowed(tools::Tool& tool) : m_tool(tool) {}
    [[nodiscard]] tools::ToolInfo info() const override { return m_tool.info(); }
    void activate(tools::ToolContext& c) override { m_tool.activate(c); }
    void deactivate(tools::ToolContext& c) override { m_tool.deactivate(c); }
    void pointerDown(tools::ToolContext& c, const tools::PointerEvent& e) override { m_tool.pointerDown(c, e); }
    void pointerMove(tools::ToolContext& c, const tools::PointerEvent& e) override { m_tool.pointerMove(c, e); }
    void pointerUp(tools::ToolContext& c, const tools::PointerEvent& e) override { m_tool.pointerUp(c, e); }
    bool commit(tools::ToolContext& c) override { return m_tool.commit(c); }
    void cancel(tools::ToolContext& c) override { m_tool.cancel(c); }
    bool keyInput(tools::ToolContext& c, const tools::KeyInput& k) override { return m_tool.keyInput(c, k); }

private:
    tools::Tool& m_tool;
};

} // namespace

bool insideToolCallback() { return g_toolCallbacks > 0; }

void fillTools(zen_host_table& t) {
    t.zen_register_tool = registerTool;
    t.zen_tool_document = toolDocument;
    t.zen_tool_scale = toolScale;
    t.zen_tool_set_cursor = setCursor;
    t.zen_tool_set_overlay_rect = setOverlayRect;
    t.zen_tool_set_overlay_points = setOverlayPoints;
    t.zen_tool_setting = toolSetting;
}

} // namespace zen::plugins::host

namespace zen::plugins {

std::unique_ptr<tools::Tool> borrowTool(tools::Tool& tool) { return std::make_unique<host::Borrowed>(tool); }

} // namespace zen::plugins
