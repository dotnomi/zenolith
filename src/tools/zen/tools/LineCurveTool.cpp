// SPDX-License-Identifier: GPL-3.0-or-later
// Line/Curve (TOOL-18). Dragging creates a line with four points (ends + two inner ones),
// which stay movable until finished. Curve type and style take effect immediately.
// As in the original 5.2: every edit is a history step, Enter finishes.
#include <zen/core/History.h>
#include <zen/core/Stroke.h>
#include <zen/core/TileDiffHistoryItem.h>
#include <zen/tools/ToolRegistry.h>

#include <array>
#include <cmath>
#include <numbers>

namespace zen::tools {

namespace {

constexpr double kHandleRadius = 8.0;

class LineCurveTool final : public Tool {
public:
    ToolInfo info() const override { return catalogInfo("line-curve"); }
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
        if (!doc || m_drag != kNone || (e.button != PointerButton::Left && e.button != PointerButton::Right)) {
            return;
        }
        if (m_editing && !stillValid(ctx)) {
            drop(ctx);
        }
        if (m_editing) {
            const int handle = hitHandle(ctx, e);
            if (handle >= 0) {
                m_drag = handle;
                m_button = e.button;
                m_stepBefore = surface(ctx).snapshot();
                return;
            }
            finish(ctx); // click elsewhere: finish and start anew
        }
        m_layer = doc->activeLayerIndex();
        m_before = doc->layer(m_layer).surface.snapshot();
        m_stepBefore = m_before;
        m_color = e.button == PointerButton::Right ? ctx.secondaryColor() : ctx.primaryColor();
        m_otherColor = e.button == PointerButton::Right ? ctx.primaryColor() : ctx.secondaryColor();
        m_origin = {e.docX, e.docY};
        m_points.fill(m_origin);
        m_style = styleFromSettings(ctx);
        m_drag = kNew;
        m_button = e.button;
        m_editing = true;
        m_doc = doc;
        m_historyPosition = doc->history().position();
        m_historyCount = doc->history().count();
        updateOverlay(ctx);
    }

    void pointerMove(ToolContext& ctx, const PointerEvent& e) override {
        if (m_drag == kNone) {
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
        if (m_drag == kNew) {
            if (e.modifiers.shift) {
                p = snapAngle(m_origin, p);
            }
            for (int i = 0; i < 4; ++i) {
                const double t = i / 3.0;
                m_points[std::size_t(i)] = {m_origin.x + (p.x - m_origin.x) * t, m_origin.y + (p.y - m_origin.y) * t};
            }
        } else {
            if (e.modifiers.shift && (m_drag == 0 || m_drag == 3)) {
                p = snapAngle(m_points[m_drag == 0 ? 3 : 0], p);
            }
            m_points[std::size_t(m_drag)] = p;
        }
        render(ctx);
        updateOverlay(ctx);
    }

    void pointerUp(ToolContext& ctx, const PointerEvent& e) override {
        if (m_drag == kNone || e.button != m_button) {
            return;
        }
        const int drag = m_drag;
        m_drag = kNone;
        if (drag == kNew && m_points[0] == m_points[3]) {
            drop(ctx); // a click without dragging draws nothing
            return;
        }
        pushStep(ctx, drag == kNew ? "Line / Curve Shape" : "Edit Line / Curve");
    }

    void settingsChanged(ToolContext& ctx) override {
        if (!m_editing || m_drag != kNone || !stillValid(ctx)) {
            return;
        }
        const Style next = styleFromSettings(ctx);
        if (next == m_style) {
            return;
        }
        const bool typeOnly = next.curve != m_style.curve && next.stroke.width == m_style.stroke.width;
        m_style = next;
        m_stepBefore = surface(ctx).snapshot();
        render(ctx);
        pushStep(ctx, typeOnly ? "Change Line Type" : "Edit Line / Curve");
    }

private:
    static constexpr int kNone = -2;
    static constexpr int kNew = -1;

    struct Style {
        core::CurveType curve = core::CurveType::Spline;
        core::StrokeStyle stroke;
        core::PaintBlend blend = core::PaintBlend::Normal;
        core::BlendMode mode = core::BlendMode::Normal;
        int hatch = 0; ///< OPT-04
        friend bool operator==(const Style& a, const Style& b) {
            return a.hatch == b.hatch && a.curve == b.curve && a.stroke.width == b.stroke.width && a.stroke.startCap == b.stroke.startCap &&
                   a.stroke.endCap == b.stroke.endCap && a.stroke.dash == b.stroke.dash &&
                   a.stroke.antialias == b.stroke.antialias && a.blend == b.blend && a.mode == b.mode;
        }
    };

    static Style styleFromSettings(ToolContext& ctx) {
        const ToolSettings& s = ctx.settings();
        Style st;
        st.curve = s.curveType;
        st.stroke.width = s.brushWidth;
        st.stroke.startCap = s.lineStartCap;
        st.stroke.endCap = s.lineEndCap;
        st.stroke.dash = s.lineDash;
        st.stroke.antialias = s.antialias;
        st.blend = s.blend;
        st.mode = s.blendMode;
        st.hatch = s.fillHatch;
        return st;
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
        int best = -1;
        double bestDist = r;
        for (int i = 3; i >= 0; --i) { // end points first if points lie on top of each other
            const core::PointF& p = m_points[std::size_t(i)];
            const double d = std::hypot(e.docX - p.x, e.docY - p.y);
            if (d <= bestDist) {
                best = i;
                bestDist = d;
            }
        }
        return best;
    }

    void render(ToolContext& ctx) {
        core::Document* doc = ctx.document();
        core::TiledSurface& s = surface(ctx);
        for (int i = 0; i < s.tileCount(); ++i) {
            if (s.tileAt(i) != m_before[std::size_t(i)]) {
                s.setTileAt(i, m_before[std::size_t(i)]);
            }
        }
        core::StrokeRasterizer raster(*doc, m_layer, m_color, m_style.blend, m_style.mode);
        raster.setFill({m_style.hatch, m_color, m_otherColor});
        const std::vector<core::PointF> pts(m_points.begin(), m_points.end());
        core::strokePolyline(raster, core::flattenCurve(m_style.curve, pts), m_style.stroke);
        const core::Rect dirty = raster.takeDirtyRect();
        doc->notifyPixelsChanged(m_layer, dirty.united(m_lastDirty));
        m_lastDirty = dirty;
    }

    void pushStep(ToolContext& ctx, const char* name) {
        core::Document* doc = ctx.document();
        if (auto item = core::TileDiffHistoryItem::create(name, info().iconName, m_layer, m_stepBefore,
                                                          doc->layer(m_layer).surface)) {
            doc->history().push(std::move(item));
        }
        m_historyPosition = doc->history().position();
        m_historyCount = doc->history().count();
    }

    void updateOverlay(ToolContext& ctx) {
        if (!m_editing) {
            ctx.setOverlayHandles(std::nullopt);
            return;
        }
        ctx.setOverlayHandles(OverlayHandles{{m_points.begin(), m_points.end()}, m_style.curve == core::CurveType::Bezier, m_hot});
    }

    void finish(ToolContext& ctx) {
        if (m_drag != kNone) {
            const int drag = m_drag;
            m_drag = kNone;
            if (drag == kNew && m_points[0] == m_points[3]) {
                drop(ctx);
                return;
            }
            pushStep(ctx, drag == kNew ? "Line / Curve Shape" : "Edit Line / Curve");
        }
        if (m_editing && stillValid(ctx)) {
            ctx.document()->history().push(
                std::make_unique<core::MarkerHistoryItem>("Finish Line / Curve", info().iconName));
        }
        drop(ctx);
    }

    void drop(ToolContext& ctx) {
        m_editing = false;
        m_drag = kNone;
        m_hot = -1;
        m_before.clear();
        m_stepBefore.clear();
        m_lastDirty = {};
        ctx.setOverlayHandles(std::nullopt);
        ctx.setCursor(CursorShape::Crosshair);
    }

    bool m_editing = false;
    int m_drag = kNone;
    PointerButton m_button = PointerButton::None;
    int m_hot = -1;
    int m_layer = 0;
    core::ColorBgra m_color;
    core::ColorBgra m_otherColor; ///< background of the hatch
    core::PointF m_origin;
    std::array<core::PointF, 4> m_points{};
    Style m_style;
    core::Rect m_lastDirty;
    std::vector<core::TilePtr> m_before;
    std::vector<core::TilePtr> m_stepBefore;
    const core::Document* m_doc = nullptr;
    int m_historyPosition = -1;
    int m_historyCount = -1;
};

} // namespace

std::unique_ptr<Tool> createLineCurveTool() { return std::make_unique<LineCurveTool>(); }

} // namespace zen::tools
