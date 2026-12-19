// SPDX-License-Identifier: GPL-3.0-or-later
// Shapes (TOOL-19). Dragging draws the chosen shape (Shift: equal sides, Alt: from the
// center). Until finished it can be moved and scaled via the eight handles; options take
// effect immediately. History entries as in the original 5.2: "<Shape> Shape" when drawing,
// "Edit <Shape>" on every change. Rotation is still missing ⚠︎.
#include <zen/core/Translate.h>
#include <zen/core/Shapes.h>
#include <zen/core/Stroke.h>
#include <zen/core/TileDiffHistoryItem.h>
#include <zen/tools/ToolRegistry.h>

#include <cmath>
#include <string>

namespace zen::tools {

namespace {

constexpr double kHandleRadius = 7.0;

class ShapesTool final : public Tool {
public:
    ToolInfo info() const override { return catalogInfo("shapes"); }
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
            if (handle >= 0 || inside(e)) {
                m_drag = handle >= 0 ? Drag::Handle : Drag::Move;
                m_handle = handle;
                m_button = e.button;
                m_grab = {e.docX, e.docY};
                m_grabA = m_a;
                m_grabB = m_b;
                m_stepBefore = surface(ctx).snapshot();
                return;
            }
            finish(ctx);
        }
        m_layer = doc->activeLayerIndex();
        m_before = doc->layer(m_layer).surface.snapshot();
        m_stepBefore = m_before;
        const bool right = e.button == PointerButton::Right;
        m_outlineColor = right ? ctx.secondaryColor() : ctx.primaryColor();
        m_fillColor = right ? ctx.primaryColor() : ctx.secondaryColor();
        m_style = styleFromSettings(ctx);
        m_origin = {std::round(e.docX), std::round(e.docY)}; // shapes lie on the pixel grid
        m_a = m_b = m_origin;
        m_drag = Drag::New;
        m_button = e.button;
        m_editing = true;
        m_doc = doc;
        m_historyPosition = doc->history().position();
        m_historyCount = doc->history().count();
    }

    void pointerMove(ToolContext& ctx, const PointerEvent& e) override {
        if (m_drag == Drag::None) {
            if (m_editing) {
                const int hot = hitHandle(ctx, e);
                ctx.setCursor(hot >= 0 ? cursorFor(hot) : inside(e) ? CursorShape::Move : CursorShape::Crosshair);
            }
            return;
        }
        const core::PointF p{std::round(e.docX), std::round(e.docY)}; // snap to the pixel grid
        switch (m_drag) {
        case Drag::New: {
            double dx = p.x - m_origin.x;
            double dy = p.y - m_origin.y;
            if (e.modifiers.shift) { // equal sides
                const double m = std::max(std::abs(dx), std::abs(dy));
                dx = std::copysign(m, dx);
                dy = std::copysign(m, dy);
            }
            if (e.modifiers.alt) { // from the center
                m_a = {m_origin.x - dx, m_origin.y - dy};
            } else {
                m_a = m_origin;
            }
            m_b = {m_origin.x + dx, m_origin.y + dy};
            break;
        }
        case Drag::Move: {
            const double dx = std::round(e.docX - m_grab.x); // by whole pixels
            const double dy = std::round(e.docY - m_grab.y);
            m_a = {m_grabA.x + dx, m_grabA.y + dy};
            m_b = {m_grabB.x + dx, m_grabB.y + dy};
            break;
        }
        case Drag::Handle:
            resizeTo(p, e.modifiers.shift);
            break;
        case Drag::None:
            break;
        }
        render(ctx);
        updateOverlay(ctx);
    }

    void pointerUp(ToolContext& ctx, const PointerEvent& e) override {
        if (m_drag == Drag::None || e.button != m_button) {
            return;
        }
        const Drag drag = m_drag;
        m_drag = Drag::None;
        if (drag == Drag::New && (m_a.x == m_b.x || m_a.y == m_b.y)) {
            drop(ctx); // no area: draw nothing
            return;
        }
        pushStep(ctx, drag == Drag::New ? "%1 Shape" : "Edit %1");
        updateOverlay(ctx);
    }

    void settingsChanged(ToolContext& ctx) override {
        if (!m_editing || m_drag != Drag::None || !stillValid(ctx)) {
            return;
        }
        const Style next = styleFromSettings(ctx);
        if (next == m_style) {
            return;
        }
        m_style = next;
        m_stepBefore = surface(ctx).snapshot();
        render(ctx);
        pushStep(ctx, "Edit %1");
    }

private:
    enum class Drag { None, New, Move, Handle };

    struct Style {
        core::ShapeKind kind = core::ShapeKind::Rectangle;
        core::ShapeDrawType drawType = core::ShapeDrawType::Outline;
        core::StrokeStyle stroke;
        core::PaintBlend blend = core::PaintBlend::Normal;
        core::BlendMode mode = core::BlendMode::Normal;
        int hatch = 0; ///< OPT-04
        friend bool operator==(const Style& a, const Style& b) {
            return a.hatch == b.hatch && a.kind == b.kind && a.drawType == b.drawType && a.stroke.width == b.stroke.width &&
                   a.stroke.dash == b.stroke.dash && a.stroke.antialias == b.stroke.antialias && a.blend == b.blend &&
                   a.mode == b.mode;
        }
    };

    static Style styleFromSettings(ToolContext& ctx) {
        const ToolSettings& s = ctx.settings();
        Style st;
        st.kind = s.shapeKind;
        st.drawType = s.shapeDrawType;
        st.stroke.width = s.brushWidth;
        st.stroke.dash = s.lineDash;
        st.stroke.antialias = s.antialias;
        st.blend = s.blend;
        st.mode = s.blendMode;
        st.hatch = s.fillHatch;
        return st;
    }

    // Handles: 0 top left, 1 top, 2 top right, 3 right, 4 bottom right, 5 bottom, 6 bottom left, 7 left
    [[nodiscard]] std::array<core::PointF, 8> handles() const {
        const double x0 = std::min(m_a.x, m_b.x), x1 = std::max(m_a.x, m_b.x);
        const double y0 = std::min(m_a.y, m_b.y), y1 = std::max(m_a.y, m_b.y);
        const double cx = (x0 + x1) / 2, cy = (y0 + y1) / 2;
        return {{{x0, y0}, {cx, y0}, {x1, y0}, {x1, cy}, {x1, y1}, {cx, y1}, {x0, y1}, {x0, cy}}};
    }

    static CursorShape cursorFor(int handle) {
        switch (handle) {
        case 0:
        case 4:
            return CursorShape::SizeFDiag;
        case 2:
        case 6:
            return CursorShape::SizeBDiag;
        case 1:
        case 5:
            return CursorShape::SizeVer;
        default:
            return CursorShape::SizeHor;
        }
    }

    /// Drag a handle; with Shift the shape stays square: at a corner the opposite corner stays
    /// fixed, at an edge the center of the other direction.
    void resizeTo(core::PointF p, bool square) {
        double x0 = std::min(m_grabA.x, m_grabB.x), x1 = std::max(m_grabA.x, m_grabB.x);
        double y0 = std::min(m_grabA.y, m_grabB.y), y1 = std::max(m_grabA.y, m_grabB.y);
        switch (m_handle) {
        case 0: x0 = p.x; y0 = p.y; break;
        case 1: y0 = p.y; break;
        case 2: x1 = p.x; y0 = p.y; break;
        case 3: x1 = p.x; break;
        case 4: x1 = p.x; y1 = p.y; break;
        case 5: y1 = p.y; break;
        case 6: x0 = p.x; y1 = p.y; break;
        case 7: x0 = p.x; break;
        default: break;
        }
        if (square) {
            const double w = x1 - x0;
            const double h = y1 - y0;
            const double side = (m_handle == 1 || m_handle == 5)   ? std::abs(h)
                                : (m_handle == 3 || m_handle == 7) ? std::abs(w)
                                                                   : std::max(std::abs(w), std::abs(h));
            const double sw = std::copysign(side, w == 0 ? 1.0 : w);
            const double sh = std::copysign(side, h == 0 ? 1.0 : h);
            switch (m_handle) {
            case 0: x0 = x1 - sw; y0 = y1 - sh; break;
            case 2: x1 = x0 + sw; y0 = y1 - sh; break;
            case 4: x1 = x0 + sw; y1 = y0 + sh; break;
            case 6: x0 = x1 - sw; y1 = y0 + sh; break;
            case 1: case 5: { // width follows height, centered
                const double cx = std::round((x0 + x1) / 2);
                x0 = cx - std::floor(side / 2);
                x1 = x0 + side;
                break;
            }
            case 3: case 7: { // height follows width, centered
                const double cy = std::round((y0 + y1) / 2);
                y0 = cy - std::floor(side / 2);
                y1 = y0 + side;
                break;
            }
            default: break;
            }
        }
        m_a = {x0, y0};
        m_b = {x1, y1};
    }

    [[nodiscard]] bool inside(const PointerEvent& e) const {
        return e.docX >= std::min(m_a.x, m_b.x) && e.docX <= std::max(m_a.x, m_b.x) &&
               e.docY >= std::min(m_a.y, m_b.y) && e.docY <= std::max(m_a.y, m_b.y);
    }

    core::TiledSurface& surface(ToolContext& ctx) { return ctx.document()->layer(m_layer).surface; }

    bool stillValid(ToolContext& ctx) const {
        const core::Document* doc = ctx.document();
        return doc && doc == m_doc && m_layer < doc->layerCount() && doc->activeLayerIndex() == m_layer &&
               doc->history().position() == m_historyPosition && doc->history().count() == m_historyCount;
    }

    int hitHandle(ToolContext& ctx, const PointerEvent& e) const {
        const double r = kHandleRadius / std::max(ctx.scale(), 1e-6);
        const auto hs = handles();
        for (int i = 0; i < 8; ++i) {
            if (std::abs(e.docX - hs[std::size_t(i)].x) <= r && std::abs(e.docY - hs[std::size_t(i)].y) <= r) {
                return i;
            }
        }
        return -1;
    }

    void render(ToolContext& ctx) {
        core::Document* doc = ctx.document();
        core::TiledSurface& s = surface(ctx);
        for (int i = 0; i < s.tileCount(); ++i) {
            if (s.tileAt(i) != m_before[std::size_t(i)]) {
                s.setTileAt(i, m_before[std::size_t(i)]);
            }
        }
        const auto polys = core::shapeOutline(m_style.kind, m_a, m_b);
        core::Rect dirty;
        if (m_style.drawType != core::ShapeDrawType::Outline) {
            // "Filled shape": primary color; with outline: fill in the secondary color ⚠︎
            const core::ColorBgra fill =
                m_style.drawType == core::ShapeDrawType::Filled ? m_outlineColor : m_fillColor;
            core::StrokeRasterizer raster(*doc, m_layer, fill, m_style.blend, m_style.mode);
            // Hatch: foreground = color of the area, background = the other color ⚠︎
            raster.setFill({m_style.hatch, fill, fill == m_outlineColor ? m_fillColor : m_outlineColor});
            raster.addPolygons(polys, m_style.stroke.antialias);
            dirty = dirty.united(raster.takeDirtyRect());
        }
        if (m_style.drawType != core::ShapeDrawType::Filled) {
            core::StrokeRasterizer raster(*doc, m_layer, m_outlineColor, m_style.blend, m_style.mode);
            raster.setFill({m_style.hatch, m_outlineColor, m_fillColor});
            for (const auto& poly : polys) {
                if (poly.size() < 2) {
                    continue;
                }
                std::vector<core::PointF> closed = poly;
                closed.push_back(poly[0]);
                if (m_style.stroke.dash == core::DashStyle::Solid) {
                    closed.push_back(poly[1]); // also join the corner at the start
                }
                core::strokePolyline(raster, closed, m_style.stroke);
            }
            dirty = dirty.united(raster.takeDirtyRect());
        }
        doc->notifyPixelsChanged(m_layer, dirty.united(m_lastDirty));
        m_lastDirty = dirty;
    }

    void pushStep(ToolContext& ctx, const char* pattern) {
        core::Document* doc = ctx.document();
        // Translatable pattern with the translated shape name (history entry)
        std::string name = core::tr(pattern);
        const std::size_t at = name.find("%1");
        if (at != std::string::npos) {
            name.replace(at, 2, core::tr(std::string(core::shapeName(m_style.kind)).c_str()));
        }
        if (auto item = core::TileDiffHistoryItem::create(name, info().iconName, m_layer, m_stepBefore,
                                                          doc->layer(m_layer).surface)) {
            doc->history().push(std::move(item));
        }
        m_historyPosition = doc->history().position();
        m_historyCount = doc->history().count();
    }

    void updateOverlay(ToolContext& ctx) {
        if (!m_editing) {
            ctx.setOverlayFrame(std::nullopt);
            return;
        }
        const auto hs = handles();
        OverlayFrame frame;
        frame.corners = {hs[0], hs[2], hs[4], hs[6]};
        frame.handles = m_drag != Drag::New;
        ctx.setOverlayFrame(frame);
    }

    void finish(ToolContext& ctx) {
        if (m_drag != Drag::None) {
            const Drag drag = m_drag;
            m_drag = Drag::None;
            if (!(drag == Drag::New && (m_a.x == m_b.x || m_a.y == m_b.y))) {
                pushStep(ctx, drag == Drag::New ? "%1 Shape" : "Edit %1");
            }
        }
        drop(ctx);
    }

    void drop(ToolContext& ctx) {
        m_editing = false;
        m_drag = Drag::None;
        m_before.clear();
        m_stepBefore.clear();
        m_lastDirty = {};
        ctx.setOverlayFrame(std::nullopt);
        ctx.setCursor(CursorShape::Crosshair);
    }

    bool m_editing = false;
    Drag m_drag = Drag::None;
    int m_handle = -1;
    PointerButton m_button = PointerButton::None;
    int m_layer = 0;
    core::ColorBgra m_outlineColor;
    core::ColorBgra m_fillColor;
    core::PointF m_origin, m_a, m_b, m_grab, m_grabA, m_grabB;
    Style m_style;
    core::Rect m_lastDirty;
    std::vector<core::TilePtr> m_before;
    std::vector<core::TilePtr> m_stepBefore;
    const core::Document* m_doc = nullptr;
    int m_historyPosition = -1;
    int m_historyCount = -1;
};

} // namespace

std::unique_ptr<Tool> createShapesTool() { return std::make_unique<ShapesTool>(); }

} // namespace zen::tools
