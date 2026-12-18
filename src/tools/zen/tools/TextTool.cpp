// SPDX-License-Identifier: GPL-3.0-or-later
// Text (TOOL-17). A click sets the caret, typing writes in the primary color, Enter
// starts a new line. Until finished the text stays editable: font and options take effect
// immediately, the handle at the bottom right moves it. A click elsewhere finishes it and
// starts new text. As in the original 5.2, a "Text" history entry is only created when
// finishing. The canvas provides the text layout (ToolContext::layoutText).
#include <zen/core/TileDiffHistoryItem.h>
#include <zen/tools/ToolRegistry.h>

#include <algorithm>
#include <cmath>

namespace zen::tools {

namespace {

constexpr double kHandleSize = 10.0; ///< handle size in view pixels

class TextTool final : public Tool {
public:
    ToolInfo info() const override { return catalogInfo("text"); }
    void activate(ToolContext& ctx) override { ctx.setCursor(CursorShape::Text); }
    void deactivate(ToolContext& ctx) override { finish(ctx); }
    bool commit(ToolContext& ctx) override {
        finish(ctx);
        return true;
    }
    void cancel(ToolContext& ctx) override { finish(ctx); } // ⚠︎ Esc behavior in the original unclear
    [[nodiscard]] bool capturesKeyboard() const override { return m_editing; }

    void documentChanged(ToolContext& ctx) override {
        if (m_editing && !stillValid(ctx)) {
            drop(ctx);
        }
    }

    void settingsChanged(ToolContext& ctx) override {
        if (m_editing && stillValid(ctx)) {
            render(ctx);
        }
    }

    void pointerDown(ToolContext& ctx, const PointerEvent& e) override {
        core::Document* doc = ctx.document();
        if (!doc || e.button != PointerButton::Left) {
            return;
        }
        if (m_editing && !stillValid(ctx)) {
            drop(ctx);
        }
        if (m_editing) {
            if (onHandle(ctx, e)) {
                m_dragging = true;
                m_grab = {e.docX - m_origin.x, e.docY - m_origin.y};
                return;
            }
            if (insideText(e)) {
                m_cursor = nearestCaret(e.docX - m_origin.x, e.docY - m_origin.y);
                updateOverlay(ctx);
                return;
            }
            finish(ctx);
        }
        // the click point lies in the middle of the first line (as observed in the original ⚠︎)
        m_layer = doc->activeLayerIndex();
        m_before = doc->layer(m_layer).surface.snapshot();
        m_text.clear();
        m_cursor = 0;
        m_editing = true;
        m_doc = doc;
        m_historyPosition = doc->history().position();
        m_historyCount = doc->history().count();
        m_layout = ctx.layoutText(request(ctx, U"X"));
        m_origin = {std::round(e.docX), std::round(e.docY - m_layout.lineHeight / 2)};
        render(ctx);
    }

    void pointerMove(ToolContext& ctx, const PointerEvent& e) override {
        if (m_dragging) {
            m_origin = {std::round(e.docX - m_grab.x), std::round(e.docY - m_grab.y)};
            render(ctx);
            return;
        }
        if (m_editing) {
            ctx.setCursor(onHandle(ctx, e) ? CursorShape::Move : CursorShape::Text);
        }
    }

    void pointerUp(ToolContext& /*ctx*/, const PointerEvent& /*e*/) override { m_dragging = false; }

    bool keyInput(ToolContext& ctx, const KeyInput& key) override {
        if (!m_editing) {
            return false;
        }
        if (!stillValid(ctx)) {
            drop(ctx);
            return false;
        }
        using K = KeyInput::Key;
        switch (key.key) {
        case K::None:
            if (key.text.empty()) {
                return false;
            }
            for (char32_t c : key.text) {
                if (c >= 0x20 && c != 0x7f) {
                    m_text.insert(m_text.begin() + std::ptrdiff_t(m_cursor), c);
                    ++m_cursor;
                }
            }
            break;
        case K::Return:
            m_text.insert(m_text.begin() + std::ptrdiff_t(m_cursor), U'\n');
            ++m_cursor;
            break;
        case K::Backspace:
            if (m_cursor > 0) {
                m_text.erase(m_cursor - 1, 1);
                --m_cursor;
            }
            break;
        case K::Delete:
            if (m_cursor < m_text.size()) {
                m_text.erase(m_cursor, 1);
            }
            break;
        case K::Left:
            m_cursor = m_cursor > 0 ? m_cursor - 1 : 0;
            break;
        case K::Right:
            m_cursor = std::min(m_text.size(), m_cursor + 1);
            break;
        case K::Home:
            while (m_cursor > 0 && m_text[m_cursor - 1] != U'\n') {
                --m_cursor;
            }
            break;
        case K::End:
            while (m_cursor < m_text.size() && m_text[m_cursor] != U'\n') {
                ++m_cursor;
            }
            break;
        case K::Up:
        case K::Down:
            moveVertical(key.key == K::Up ? -1 : 1);
            break;
        case K::Escape:
            finish(ctx);
            return true;
        }
        render(ctx);
        return true;
    }

private:
    TextRequest request(ToolContext& ctx, std::u32string text) const {
        const ToolSettings& s = ctx.settings();
        TextRequest r;
        r.text = std::move(text);
        r.style = s.text;
        const double dpi = s.text.fixed96 || !ctx.document() ? 96.0 : ctx.document()->dpiY();
        r.pixelSize = std::max(1.0, s.text.pointSize * dpi / 72.0);
        r.antialias = s.antialias;
        return r;
    }

    [[nodiscard]] core::PointF handlePos() const {
        // bottom right next to the text
        return {m_origin.x + m_layout.width + 4, m_origin.y + m_layout.height + 4};
    }

    bool onHandle(ToolContext& ctx, const PointerEvent& e) const {
        const double r = kHandleSize / std::max(ctx.scale(), 1e-6);
        const core::PointF h = handlePos();
        return std::abs(e.docX - h.x) <= r && std::abs(e.docY - h.y) <= r;
    }

    [[nodiscard]] bool insideText(const PointerEvent& e) const {
        const double w = std::max(m_layout.width, 4.0);
        return e.docX >= m_origin.x - 2 && e.docX <= m_origin.x + w + 2 && e.docY >= m_origin.y &&
               e.docY <= m_origin.y + std::max(m_layout.height, m_layout.lineHeight);
    }

    [[nodiscard]] std::size_t nearestCaret(double x, double y) const {
        std::size_t best = m_cursor;
        double bestDist = 1e300;
        for (std::size_t i = 0; i < m_layout.carets.size(); ++i) {
            const auto& c = m_layout.carets[i];
            const double dy = y < c.y ? c.y - y : (y > c.y + c.height ? y - c.y - c.height : 0);
            const double d = dy * 1e6 + std::abs(x - c.x);
            if (d < bestDist) {
                bestDist = d;
                best = i;
            }
        }
        return std::min(best, m_text.size());
    }

    void moveVertical(int dir) {
        if (m_cursor >= m_layout.carets.size()) {
            return;
        }
        const auto& c = m_layout.carets[m_cursor];
        const double targetY = c.y + c.height / 2 + dir * m_layout.lineHeight;
        if (targetY < 0 || targetY > m_layout.height) {
            return; // first or last line: the caret stays put
        }
        m_cursor = nearestCaret(c.x, targetY);
    }

    bool stillValid(ToolContext& ctx) const {
        const core::Document* doc = ctx.document();
        return doc && doc == m_doc && m_layer < doc->layerCount() && doc->activeLayerIndex() == m_layer &&
               doc->history().position() == m_historyPosition && doc->history().count() == m_historyCount;
    }

    void render(ToolContext& ctx) {
        core::Document* doc = ctx.document();
        core::TiledSurface& s = doc->layer(m_layer).surface;
        for (int i = 0; i < s.tileCount(); ++i) {
            if (s.tileAt(i) != m_before[std::size_t(i)]) {
                s.setTileAt(i, m_before[std::size_t(i)]);
            }
        }
        m_layout = ctx.layoutText(request(ctx, m_text));
        core::Rect dirty;
        if (!m_text.empty() && !m_layout.mask.empty()) {
            const ToolSettings& st = ctx.settings();
            core::StrokeRasterizer raster(*doc, m_layer, ctx.primaryColor(), st.blend, st.blendMode);
            raster.addMask(int(m_origin.x) + m_layout.maskX, int(m_origin.y) + m_layout.maskY, m_layout.maskWidth,
                           m_layout.maskHeight, m_layout.mask);
            dirty = raster.takeDirtyRect();
        }
        doc->notifyPixelsChanged(m_layer, dirty.united(m_lastDirty));
        m_lastDirty = dirty;
        updateOverlay(ctx);
    }

    void updateOverlay(ToolContext& ctx) {
        if (!m_editing) {
            ctx.setOverlayCaret(std::nullopt);
            ctx.setOverlayHandles(std::nullopt);
            return;
        }
        if (m_cursor < m_layout.carets.size()) {
            const auto& c = m_layout.carets[m_cursor];
            ctx.setOverlayCaret(std::array<core::PointF, 2>{core::PointF{m_origin.x + c.x, m_origin.y + c.y},
                                                            core::PointF{m_origin.x + c.x, m_origin.y + c.y + c.height}});
        } else {
            ctx.setOverlayCaret(std::array<core::PointF, 2>{
                core::PointF{m_origin.x, m_origin.y}, core::PointF{m_origin.x, m_origin.y + m_layout.lineHeight}});
        }
        OverlayHandles h;
        h.points = {handlePos()};
        ctx.setOverlayHandles(h);
    }

    void finish(ToolContext& ctx) {
        if (m_editing && stillValid(ctx) && !m_text.empty()) {
            core::Document* doc = ctx.document();
            if (auto item = core::TileDiffHistoryItem::create("Text", info().iconName, m_layer, m_before,
                                                              doc->layer(m_layer).surface)) {
                doc->history().push(std::move(item));
            }
        }
        drop(ctx);
    }

    void drop(ToolContext& ctx) {
        m_editing = false;
        m_dragging = false;
        m_text.clear();
        m_cursor = 0;
        m_before.clear();
        m_lastDirty = {};
        m_layout = {};
        ctx.setOverlayCaret(std::nullopt);
        ctx.setOverlayHandles(std::nullopt);
        ctx.setCursor(CursorShape::Text);
    }

    bool m_editing = false;
    bool m_dragging = false;
    std::u32string m_text;
    std::size_t m_cursor = 0;
    core::PointF m_origin;
    core::PointF m_grab;
    int m_layer = 0;
    TextLayout m_layout;
    core::Rect m_lastDirty;
    std::vector<core::TilePtr> m_before;
    const core::Document* m_doc = nullptr;
    int m_historyPosition = -1;
    int m_historyCount = -1;
};

} // namespace

std::unique_ptr<Tool> createTextTool() { return std::make_unique<TextTool>(); }

} // namespace zen::tools
