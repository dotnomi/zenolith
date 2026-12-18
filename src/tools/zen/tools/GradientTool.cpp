// SPDX-License-Identifier: GPL-3.0-or-later
// Gradient (TOOL-10). Stays editable after dragging: start and end point can be moved,
// right-clicking a point swaps the colors, options take effect immediately.
// Enter or a click elsewhere finishes it.
#include <zen/core/Gradient.h>
#include <zen/core/TileDiffHistoryItem.h>
#include <zen/tools/ToolRegistry.h>

#include <cmath>
#include <numbers>

namespace zen::tools {

namespace {

constexpr double kHandleRadius = 8.0; // hit radius in view pixels

class GradientTool final : public Tool {
public:
    ToolInfo info() const override { return catalogInfo("gradient"); }
    void activate(ToolContext& ctx) override { ctx.setCursor(CursorShape::Crosshair); }
    void deactivate(ToolContext& ctx) override { finish(ctx); }
    bool commit(ToolContext& ctx) override {
        finish(ctx);
        return true;
    }
    void cancel(ToolContext& ctx) override { finish(ctx); } // ⚠︎ Esc not verified in the original

    void documentChanged(ToolContext& ctx) override {
        if (m_editing && !stillValid(ctx)) {
            drop(ctx);
        }
    }

    void pointerDown(ToolContext& ctx, const PointerEvent& e) override {
        core::Document* doc = ctx.document();
        if (!doc || m_drag != Drag::None || (e.button != PointerButton::Left && e.button != PointerButton::Right)) {
            return;
        }
        if (m_editing && !stillValid(ctx)) {
            drop(ctx);
        }
        if (m_editing) {
            const int handle = hitHandle(ctx, e);
            if (handle >= 0 && e.button == PointerButton::Right) {
                std::swap(m_params.startColor, m_params.endColor);
                m_stepBefore = surface(ctx).snapshot();
                render(ctx);
                pushStep(ctx, "Edit Gradient");
                return;
            }
            if (handle >= 0) {
                m_drag = handle == 0 ? Drag::Start : Drag::End;
                m_button = e.button;
                m_stepBefore = surface(ctx).snapshot();
                return;
            }
            finish(ctx); // click elsewhere: finish and start anew
        }
        m_layer = doc->activeLayerIndex();
        m_before = doc->layer(m_layer).surface.snapshot();
        m_stepBefore = m_before;
        m_params = paramsFromSettings(ctx);
        m_params.startColor = e.button == PointerButton::Right ? ctx.secondaryColor() : ctx.primaryColor();
        m_params.endColor = e.button == PointerButton::Right ? ctx.primaryColor() : ctx.secondaryColor();
        m_params.start = m_params.end = {e.docX, e.docY};
        m_drag = Drag::New;
        m_button = e.button;
        m_editing = true;
        m_doc = doc;
        m_historyPosition = doc->history().position();
        m_historyCount = doc->history().count();
        updateOverlay(ctx);
    }

    void pointerMove(ToolContext& ctx, const PointerEvent& e) override {
        if (m_drag == Drag::None) {
            if (m_editing) {
                const int hot = hitHandle(ctx, e);
                ctx.setCursor(hot >= 0 ? CursorShape::Move : CursorShape::Crosshair);
                if (hot != m_hot) {
                    m_hot = hot;
                    updateOverlay(ctx);
                }
            }
            return;
        }
        core::PointF p{e.docX, e.docY};
        const core::PointF anchor = m_drag == Drag::Start ? m_params.end : m_params.start;
        if (e.modifiers.shift) {
            p = snapAngle(anchor, p);
        }
        (m_drag == Drag::Start ? m_params.start : m_params.end) = p;
        render(ctx);
        updateOverlay(ctx);
    }

    void pointerUp(ToolContext& ctx, const PointerEvent& e) override {
        if (m_drag == Drag::None || e.button != m_button) {
            return;
        }
        const Drag drag = m_drag;
        m_drag = Drag::None;
        if (drag == Drag::New && m_params.start == m_params.end) {
            drop(ctx); // a click without dragging draws nothing
            return;
        }
        pushStep(ctx, drag == Drag::New ? "Gradient" : "Edit Gradient");
    }

    void settingsChanged(ToolContext& ctx) override {
        if (!m_editing || m_drag != Drag::None || !stillValid(ctx)) {
            return;
        }
        const core::GradientParams next = paramsFromSettings(ctx);
        if (next.type == m_params.type && next.repeat == m_params.repeat && next.alphaOnly == m_params.alphaOnly &&
            next.antialias == m_params.antialias && next.blend == m_params.blend &&
            next.blendMode == m_params.blendMode) {
            return;
        }
        m_params.type = next.type;
        m_params.repeat = next.repeat;
        m_params.alphaOnly = next.alphaOnly;
        m_params.antialias = next.antialias;
        m_params.blend = next.blend;
        m_params.blendMode = next.blendMode;
        m_stepBefore = surface(ctx).snapshot();
        render(ctx);
        pushStep(ctx, "Edit Gradient");
    }

private:
    enum class Drag { None, New, Start, End };

    static core::GradientParams paramsFromSettings(ToolContext& ctx) {
        const ToolSettings& s = ctx.settings();
        core::GradientParams p;
        p.type = s.gradientType;
        p.repeat = s.gradientRepeat;
        p.alphaOnly = s.gradientAlpha;
        p.antialias = s.antialias;
        p.blend = s.blend;
        p.blendMode = s.blendMode;
        return p;
    }

    static core::PointF snapAngle(core::PointF anchor, core::PointF p) {
        const double dx = p.x - anchor.x;
        const double dy = p.y - anchor.y;
        const double len = std::hypot(dx, dy);
        constexpr double step = std::numbers::pi / 12; // 15°
        const double angle = std::round(std::atan2(dy, dx) / step) * step;
        return {anchor.x + len * std::cos(angle), anchor.y + len * std::sin(angle)};
    }

    core::TiledSurface& surface(ToolContext& ctx) { return ctx.document()->layer(m_layer).surface; }

    bool stillValid(ToolContext& ctx) const {
        const core::Document* doc = ctx.document();
        return doc && doc == m_doc && m_layer < doc->layerCount() && doc->activeLayerIndex() == m_layer &&
               doc->history().position() == m_historyPosition && doc->history().count() == m_historyCount;
    }

    int hitHandle(ToolContext& ctx, const PointerEvent& e) const {
        const double r = kHandleRadius / std::max(ctx.scale(), 1e-6);
        const core::PointF pts[2] = {m_params.start, m_params.end};
        int best = -1;
        double bestDist = r;
        for (int i = 1; i >= 0; --i) { // end point first if both lie on top of each other
            const double d = std::hypot(e.docX - pts[i].x, e.docY - pts[i].y);
            if (d <= bestDist) {
                best = i;
                bestDist = d;
            }
        }
        return best;
    }

    void render(ToolContext& ctx) {
        core::Document* doc = ctx.document();
        const core::Rect dirty = core::renderGradient(*doc, m_layer, m_before, m_params);
        // The previous gradient may have covered a different area: report the whole selection area.
        doc->notifyPixelsChanged(m_layer, dirty.isEmpty() ? doc->bounds() : dirty);
    }

    void pushStep(ToolContext& ctx, const char* name) {
        core::Document* doc = ctx.document();
        if (auto item = core::TileDiffHistoryItem::create(name, info().iconName, m_layer, m_stepBefore,
                                                          doc->layer(m_layer).surface)) {
            doc->history().push(std::move(item));
        }
        m_doc = doc;
        m_historyPosition = doc->history().position();
        m_historyCount = doc->history().count();
    }

    void updateOverlay(ToolContext& ctx) {
        if (!m_editing) {
            ctx.setOverlayHandles(std::nullopt);
            return;
        }
        ctx.setOverlayHandles(OverlayHandles{{m_params.start, m_params.end}, true, m_hot});
    }

    void finish(ToolContext& ctx) {
        if (m_drag != Drag::None) {
            const Drag drag = m_drag;
            m_drag = Drag::None;
            if (drag == Drag::New && m_params.start == m_params.end) {
                drop(ctx);
                return;
            }
            pushStep(ctx, drag == Drag::New ? "Gradient" : "Edit Gradient");
        }
        if (m_editing && stillValid(ctx)) {
            ctx.document()->history().push(
                std::make_unique<core::MarkerHistoryItem>("Finish Gradient", info().iconName));
        }
        drop(ctx);
    }

    void drop(ToolContext& ctx) {
        m_editing = false;
        m_drag = Drag::None;
        m_hot = -1;
        m_before.clear();
        m_stepBefore.clear();
        ctx.setOverlayHandles(std::nullopt);
        ctx.setCursor(CursorShape::Crosshair);
    }

    bool m_editing = false;
    Drag m_drag = Drag::None;
    PointerButton m_button = PointerButton::None;
    int m_hot = -1;
    int m_layer = 0;
    core::GradientParams m_params;
    std::vector<core::TilePtr> m_before;     ///< layer before the gradient
    std::vector<core::TilePtr> m_stepBefore; ///< layer before the current editing step
    const core::Document* m_doc = nullptr;
    int m_historyPosition = -1;
    int m_historyCount = -1;
};

} // namespace

std::unique_ptr<Tool> createGradientTool() { return std::make_unique<GradientTool>(); }

} // namespace zen::tools
