// SPDX-License-Identifier: GPL-3.0-or-later
// Selection tools of phase 2: Rectangle (TOOL-01), Lasso (TOOL-03), Ellipse (TOOL-05),
// Magic Wand (TOOL-07), Move Selection (TOOL-04), Move Selected Pixels (TOOL-02).
#include <zen/core/Compositor.h>
#include <zen/core/Raster.h>
#include <zen/core/SelectionOperations.h>
#include <zen/core/TileDiffHistoryItem.h>
#include <zen/core/Transform.h>
#include <zen/tools/ToolRegistry.h>

#include <cmath>
#include <memory>
#include <numbers>
#include <optional>

namespace zen::tools {

namespace {

/// Combine mode from the setting and keys (OPT-01):
/// Ctrl = union, right-click = exclude, Alt = intersect, Ctrl + right-click = invert.
/// ⚠︎ Verify modifiers against the original.
core::SelectionMode modeFor(const PointerEvent& e, core::SelectionMode setting) {
    const bool right = e.button == PointerButton::Right;
    if (e.modifiers.ctrl && right) {
        return core::SelectionMode::Xor;
    }
    if (e.modifiers.ctrl) {
        return core::SelectionMode::Union;
    }
    if (right) {
        return core::SelectionMode::Exclude;
    }
    if (e.modifiers.alt) {
        return core::SelectionMode::Intersect;
    }
    return setting;
}

// --- Handles ----------------------------------------------------------------------------------

/// Handles 0 … 7: top left, top, top right, right, bottom right, bottom, bottom left, left.
core::PointF handlePoint(const core::Rect& r, int h) {
    const double l = r.left();
    const double t = r.top();
    const double rr = r.right();
    const double b = r.bottom();
    const double cx = (l + rr) / 2;
    const double cy = (t + b) / 2;
    switch (h) {
    case 0: return {l, t};
    case 1: return {cx, t};
    case 2: return {rr, t};
    case 3: return {rr, cy};
    case 4: return {rr, b};
    case 5: return {cx, b};
    case 6: return {l, b};
    default: return {l, cy};
    }
}

OverlayFrame frameFor(const core::Rect& r, const core::Affine& t, bool handles = true) {
    OverlayFrame f;
    f.corners = {t.map(handlePoint(r, 0)), t.map(handlePoint(r, 2)), t.map(handlePoint(r, 4)), t.map(handlePoint(r, 6))};
    f.handles = handles;
    return f;
}

/// Handle under the pointer (7 screen pixels snap radius) or −1.
int hitHandle(const ToolContext& ctx, const core::Rect& r, const core::Affine& t, const PointerEvent& e) {
    if (r.isEmpty()) {
        return -1;
    }
    int best = -1;
    double bestDistance = 7.0;
    for (int h = 0; h < 8; ++h) {
        const core::PointF p = t.map(handlePoint(r, h));
        const double distance = std::hypot(p.x - e.docX, p.y - e.docY) * ctx.scale();
        if (distance <= bestDistance) {
            bestDistance = distance;
            best = h;
        }
    }
    return best;
}

/// Rotation zone as in the original 5.2: just outside a corner (not on the handle), up to about
/// 30 screen pixels away ⚠︎ zone width estimated.
bool inRotateZone(const ToolContext& ctx, const core::Rect& r, const core::Affine& t, const PointerEvent& e) {
    if (r.isEmpty() || std::abs(t.determinant()) < 1e-9) {
        return false;
    }
    const core::PointF local = t.inverted().map({e.docX, e.docY});
    const bool inside = local.x >= r.left() && local.x <= r.right() && local.y >= r.top() && local.y <= r.bottom();
    if (inside) {
        return false;
    }
    for (int h = 0; h < 8; h += 2) {
        const core::PointF p = t.map(handlePoint(r, h));
        if (std::hypot(p.x - e.docX, p.y - e.docY) * ctx.scale() <= 30.0) {
            return true;
        }
    }
    return false;
}

/// Rotation cursor whose opening points from the frame center toward the pointer (i.e. the corner).
CursorShape rotateCursor(const core::Rect& r, const core::Affine& t, double x, double y) {
    const core::PointF c = t.map({(r.left() + r.right()) / 2.0, (r.top() + r.bottom()) / 2.0});
    const bool east = x >= c.x;
    const bool north = y < c.y;
    return north ? (east ? CursorShape::RotateNE : CursorShape::RotateNW)
                 : (east ? CursorShape::RotateSE : CursorShape::RotateSW);
}

/// Arrow cursor matching the handle's direction (also for a rotated frame).
CursorShape cursorForHandle(const core::Rect& r, const core::Affine& t, int h) {
    const core::PointF c = t.map({(r.left() + r.right()) / 2.0, (r.top() + r.bottom()) / 2.0});
    const core::PointF p = t.map(handlePoint(r, h));
    double angle = std::atan2(p.y - c.y, p.x - c.x) * 180.0 / std::numbers::pi;
    angle = std::fmod(angle + 360.0, 180.0);
    if (angle < 22.5 || angle >= 157.5) {
        return CursorShape::SizeHor;
    }
    if (angle < 67.5) {
        return CursorShape::SizeFDiag;
    }
    if (angle < 112.5) {
        return CursorShape::SizeVer;
    }
    return CursorShape::SizeBDiag;
}

/// New edges after dragging a handle (in coordinates of the initial rectangle).
void dragEdges(int h, core::PointF local, double& l, double& t, double& r, double& b) {
    if (h == 0 || h == 6 || h == 7) {
        l = local.x;
    }
    if (h == 2 || h == 3 || h == 4) {
        r = local.x;
    }
    if (h == 0 || h == 1 || h == 2) {
        t = local.y;
    }
    if (h == 4 || h == 5 || h == 6) {
        b = local.y;
    }
}

/// Common flow: pressing remembers the initial selection, dragging shows the result
/// live, releasing adds a history entry, Esc restores the initial state.
class ShapeSelectTool : public Tool {
public:
    void activate(ToolContext& ctx) override { ctx.setCursor(CursorShape::Crosshair); }
    void deactivate(ToolContext& ctx) override { cancel(ctx); }

    void pointerDown(ToolContext& ctx, const PointerEvent& e) override {
        core::Document* doc = ctx.document();
        if (!doc || m_active || (e.button != PointerButton::Left && e.button != PointerButton::Right)) {
            return;
        }
        m_active = true;
        m_moved = false;
        m_button = e.button;
        m_base = doc->selection();
        m_mode = modeFor(e, ctx.settings().selectionMode);
        m_startX = e.docX;
        m_startY = e.docY;
        m_size = ctx.settings().selectionSize;
        m_sizeW = std::max(1, ctx.settings().selectionWidth);
        m_sizeH = std::max(1, ctx.settings().selectionHeight);
        if (!sizable()) {
            m_size = SelectionSize::Any;
        }
        begin(e);
        if (m_size == SelectionSize::FixedSize) { // the click alone creates the selection
            m_moved = true;
            update(e);
            doc->setSelection(m_base.combined(shape(), m_mode));
        }
    }

    void pointerMove(ToolContext& ctx, const PointerEvent& e) override {
        if (!m_active) {
            return;
        }
        // Only movement of at least one screen pixel counts as dragging (otherwise a click).
        if (std::abs(e.docX - m_startX) * ctx.scale() >= 1 || std::abs(e.docY - m_startY) * ctx.scale() >= 1) {
            m_moved = true;
        }
        update(e);
        if (m_moved) {
            ctx.document()->setSelection(m_base.combined(shape(), m_mode));
        }
    }

    void pointerUp(ToolContext& ctx, const PointerEvent& e) override {
        if (!m_active || e.button != m_button) {
            return;
        }
        m_active = false;
        core::Document* doc = ctx.document();
        core::Selection result = m_moved ? m_base.combined(shape(), m_mode) : clickResult();
        doc->setSelection(m_base);
        const ToolInfo i = info();
        if (!m_moved && result.isEmpty()) {
            core::changeSelection(*doc, {}, "Deselect All", "deselect");
        } else {
            core::changeSelection(*doc, std::move(result), i.name, i.iconName);
        }
    }

    void cancel(ToolContext& ctx) override {
        if (m_active) {
            m_active = false;
            ctx.document()->setSelection(m_base);
        }
    }

protected:
    virtual void begin(const PointerEvent& /*e*/) {}
    virtual void update(const PointerEvent& e) = 0;
    [[nodiscard]] virtual bool sizable() const { return false; }

    // Size constraint at the start of dragging (rectangle and ellipse selection only)
    SelectionSize m_size = SelectionSize::Any;
    int m_sizeW = 400;
    int m_sizeH = 300;
    [[nodiscard]] virtual core::Selection shape() const = 0;
    /// Result of a click without dragging: Replace clears the selection, otherwise it stays.
    [[nodiscard]] virtual core::Selection clickResult() const {
        return m_mode == core::SelectionMode::Replace ? core::Selection{} : m_base;
    }

    double m_startX = 0;
    double m_startY = 0;
    bool m_active = false;
    bool m_moved = false;
    PointerButton m_button = PointerButton::None;
    core::Selection m_base;
    core::SelectionMode m_mode = core::SelectionMode::Replace;
};

/// Rectangle/ellipse: aligned to the pixel grid, Shift = square or circle. After dragging,
/// the shape can be adjusted with the handles as long as the selection is unchanged.
class BoxSelectTool : public ShapeSelectTool {
public:
    void activate(ToolContext& ctx) override {
        ShapeSelectTool::activate(ctx);
        showFrame(ctx);
    }

    void deactivate(ToolContext& ctx) override {
        ShapeSelectTool::deactivate(ctx);
        m_edit = -1;
        ctx.setOverlayFrame(std::nullopt);
    }

    void documentChanged(ToolContext& ctx) override {
        if (!m_active && m_edit < 0) {
            showFrame(ctx);
        }
    }

    void pointerDown(ToolContext& ctx, const PointerEvent& e) override {
        core::Document* doc = ctx.document();
        if (doc && e.button == PointerButton::Left && editable(*doc)) {
            const int h = hitHandle(ctx, boxRect(), {}, e);
            if (h >= 0) {
                m_edit = h;
                m_editBefore = doc->selection();
                return;
            }
        }
        m_shapeValid = false;
        ctx.setOverlayFrame(std::nullopt);
        ShapeSelectTool::pointerDown(ctx, e);
    }

    void pointerMove(ToolContext& ctx, const PointerEvent& e) override {
        core::Document* doc = ctx.document();
        if (m_edit >= 0 && doc) {
            double l = m_x0;
            double t = m_y0;
            double r = m_x1;
            double b = m_y1;
            dragEdges(m_edit, {std::round(e.docX), std::round(e.docY)}, l, t, r, b);
            m_x0 = std::min(l, r);
            m_x1 = std::max(l, r);
            m_y0 = std::min(t, b);
            m_y1 = std::max(t, b);
            // Dragged past the opposite edge: the handle switches sides.
            if (l > r) {
                m_edit = mirrorX(m_edit);
            }
            if (t > b) {
                m_edit = mirrorY(m_edit);
            }
            doc->setSelection(m_shapeBase.combined(shape(), m_shapeMode));
            ctx.setOverlayFrame(frameFor(boxRect(), {}));
            return;
        }
        if (!m_active && doc && editable(*doc)) {
            const int h = hitHandle(ctx, boxRect(), {}, e);
            ctx.setCursor(h >= 0 ? cursorForHandle(boxRect(), {}, h) : CursorShape::Crosshair);
        }
        ShapeSelectTool::pointerMove(ctx, e);
    }

    void pointerUp(ToolContext& ctx, const PointerEvent& e) override {
        core::Document* doc = ctx.document();
        if (m_edit >= 0 && doc) {
            m_edit = -1;
            core::Selection after = doc->selection();
            doc->setSelection(m_editBefore);
            const ToolInfo i = info();
            core::changeSelection(*doc, std::move(after), i.name, i.iconName);
            m_result = doc->selection();
            showFrame(ctx);
            return;
        }
        const bool wasDrag = m_active && m_moved && e.button == m_button;
        ShapeSelectTool::pointerUp(ctx, e);
        if (wasDrag && doc && m_x1 > m_x0 && m_y1 > m_y0) {
            m_shapeValid = true;
            m_shapeBase = m_base;
            m_shapeMode = m_mode;
            m_result = doc->selection();
        }
        showFrame(ctx);
    }

    void cancel(ToolContext& ctx) override {
        if (m_edit >= 0) {
            m_edit = -1;
            ctx.document()->setSelection(m_editBefore);
            showFrame(ctx);
            return;
        }
        ShapeSelectTool::cancel(ctx);
    }

protected:
    [[nodiscard]] bool sizable() const override { return true; }
    void update(const PointerEvent& e) override {
        double x1 = std::round(e.docX);
        double y1 = std::round(e.docY);
        double x0 = std::round(m_startX);
        double y0 = std::round(m_startY);
        if (m_size == SelectionSize::FixedSize) {
            // Fixed size: width × height in drag direction from the start point ⚠︎ anchoring not verified
            x1 = x0 + (e.docX >= m_startX ? m_sizeW : -m_sizeW);
            y1 = y0 + (e.docY >= m_startY ? m_sizeH : -m_sizeH);
        } else if (m_size == SelectionSize::FixedRatio) {
            // Fixed ratio width : height; the longer drag direction determines the size
            const double scale = std::max(std::abs(x1 - x0) / m_sizeW, std::abs(y1 - y0) / m_sizeH);
            x1 = x0 + std::round((x1 >= x0 ? 1 : -1) * scale * m_sizeW);
            y1 = y0 + std::round((y1 >= y0 ? 1 : -1) * scale * m_sizeH);
        } else if (e.modifiers.shift) {
            const double side = std::max(std::abs(x1 - x0), std::abs(y1 - y0));
            x1 = x0 + (x1 >= x0 ? side : -side);
            y1 = y0 + (y1 >= y0 ? side : -side);
        }
        m_x0 = std::min(x0, x1);
        m_y0 = std::min(y0, y1);
        m_x1 = std::max(x0, x1);
        m_y1 = std::max(y0, y1);
    }

    [[nodiscard]] core::Rect boxRect() const {
        return {int(m_x0), int(m_y0), int(m_x1 - m_x0), int(m_y1 - m_y0)};
    }

    double m_x0 = 0;
    double m_y0 = 0;
    double m_x1 = 0;
    double m_y1 = 0;

private:
    [[nodiscard]] bool editable(const core::Document& doc) const {
        return m_shapeValid && !m_active && doc.selection() == m_result && !m_result.isEmpty();
    }

    void showFrame(ToolContext& ctx) {
        core::Document* doc = ctx.document();
        if (doc && editable(*doc)) {
            ctx.setOverlayFrame(frameFor(boxRect(), {}));
        } else {
            m_shapeValid = m_shapeValid && doc && doc->selection() == m_result;
            ctx.setOverlayFrame(std::nullopt);
        }
    }

    static int mirrorX(int h) {
        constexpr int map[8] = {2, 1, 0, 7, 6, 5, 4, 3};
        return map[h];
    }
    static int mirrorY(int h) {
        constexpr int map[8] = {6, 5, 4, 3, 2, 1, 0, 7};
        return map[h];
    }

    bool m_shapeValid = false;
    int m_edit = -1;
    core::Selection m_shapeBase;
    core::SelectionMode m_shapeMode = core::SelectionMode::Replace;
    core::Selection m_result;
    core::Selection m_editBefore;
};

class RectangleSelectTool final : public BoxSelectTool {
public:
    ToolInfo info() const override { return catalogInfo("rectangle-select"); }

protected:
    core::Selection shape() const override {
        return core::Selection::fromRect(
            {int(m_x0), int(m_y0), int(m_x1 - m_x0), int(m_y1 - m_y0)});
    }
};

class EllipseSelectTool final : public BoxSelectTool {
public:
    ToolInfo info() const override { return catalogInfo("ellipse-select"); }

protected:
    core::Selection shape() const override { return core::Selection::fromEllipse(m_x0, m_y0, m_x1, m_y1); }
};

class LassoSelectTool final : public ShapeSelectTool {
public:
    ToolInfo info() const override { return catalogInfo("lasso-select"); }

protected:
    void begin(const PointerEvent& e) override { m_points = {{e.docX, e.docY}}; }
    void update(const PointerEvent& e) override {
        const core::PointF& last = m_points.back();
        if (std::hypot(e.docX - last.x, e.docY - last.y) >= 0.5) {
            m_points.push_back({e.docX, e.docY});
        }
    }
    core::Selection shape() const override { return core::Selection::fromPolygon(m_points); }

private:
    std::vector<core::PointF> m_points;
};

class MagicWandTool final : public Tool {
public:
    ToolInfo info() const override { return catalogInfo("magic-wand"); }
    void activate(ToolContext& ctx) override { ctx.setCursor(CursorShape::Crosshair); }

    void pointerDown(ToolContext& ctx, const PointerEvent& e) override {
        core::Document* doc = ctx.document();
        const core::Point seed{int(std::floor(e.docX)), int(std::floor(e.docY))};
        if (!doc || (e.button != PointerButton::Left && e.button != PointerButton::Right) ||
            !doc->bounds().contains(seed)) {
            return;
        }
        const ToolSettings& s = ctx.settings();
        std::vector<core::ColorBgra> pixels(static_cast<std::size_t>(doc->size().width) *
                                            static_cast<std::size_t>(doc->size().height));
        if (s.sampling == SampleSource::Image) {
            core::compositeRect(*doc, doc->bounds(), pixels.data(), doc->size().width);
        } else {
            doc->layer(doc->activeLayerIndex()).surface.readRect(doc->bounds(), pixels.data(), doc->size().width);
        }
        const auto mask = core::floodMask(pixels, doc->size(), seed, s.tolerance / 100.0, s.floodMode);
        const core::Selection shape = core::Selection::fromMask(mask, doc->size());
        const core::SelectionMode mode = modeFor(e, s.selectionMode);
        const ToolInfo i = info();
        core::changeSelection(*doc, doc->selection().combined(shape, mode), i.name, i.iconName);
    }
};

// --- Moving with handles ----------------------------------------------------------------------

/// Shared logic of "Move Selection" and "Move Selected Pixels":
/// dragging moves, right-dragging rotates around the center, the handles scale
/// (Shift: aspect ratio, axis or 45° steps). The content stays lifted until
/// "Finish" (Enter), a tool switch or an external change drops it.
/// Every movement is recomputed from the initial state so that rotation and scaling
/// do not accumulate errors.
class TransformToolBase : public Tool {
public:
    void activate(ToolContext& ctx) override {
        ctx.setCursor(CursorShape::Move);
        showFrame(ctx);
    }

    void deactivate(ToolContext& ctx) override {
        cancel(ctx);
        finish(ctx);
    }

    bool commit(ToolContext& ctx) override {
        finish(ctx);
        return true;
    }

    void documentChanged(ToolContext& ctx) override {
        if (m_internal || m_drag != Drag::None) {
            return;
        }
        // Undo, menu commands or similar: the lifted content is no longer valid.
        m_floating = false;
        showFrame(ctx);
    }

    void pointerDown(ToolContext& ctx, const PointerEvent& e) override {
        core::Document* doc = ctx.document();
        if (!doc || m_drag != Drag::None || (e.button != PointerButton::Left && e.button != PointerButton::Right)) {
            return;
        }
        const Guard guard(m_internal);
        // Undone in the meantime or similar, without being reported?
        if (m_floating && (doc != m_doc || doc->history().position() != m_historyPosition ||
                           doc->history().count() != m_historyCount)) {
            m_floating = false;
        }
        if (!m_floating) {
            m_transform = {};
            m_source = sourceRect(*doc);
            if (m_source.isEmpty()) {
                return;
            }
        }
        const int handle = e.button == PointerButton::Left ? hitHandle(ctx, m_source, m_transform, e) : -1;
        const bool rotateZone = e.button == PointerButton::Left && handle < 0 &&
                                inRotateZone(ctx, m_source, m_transform, e);
        m_drag = e.button == PointerButton::Right || rotateZone ? Drag::Rotate
                                                                 : (handle >= 0 ? Drag::Scale : Drag::Move);
        m_handle = handle;
        m_button = e.button;
        m_press = {e.docX, e.docY};
        m_dragStart = m_transform;
        m_changed = false;
        captureBefore(*doc);
        if (!m_floating) {
            lift(*doc);
            render(*doc, ctx.settings()); // lifted, but still in place
            m_floating = true;
            m_doc = doc;
            rememberHistory(*doc);
        }
        m_pivot = m_transform.map({(m_source.left() + m_source.right()) / 2.0, (m_source.top() + m_source.bottom()) / 2.0});
    }

    void pointerMove(ToolContext& ctx, const PointerEvent& e) override {
        if (m_drag == Drag::None) {
            hover(ctx, e);
            return;
        }
        core::Document* doc = ctx.document();
        core::Affine next = m_dragStart;
        switch (m_drag) {
        case Drag::Move: {
            double dx = e.docX - m_press.x;
            double dy = e.docY - m_press.y;
            if (e.modifiers.shift) { // Shift: horizontal or vertical only
                (std::abs(dx) >= std::abs(dy) ? dy : dx) = 0;
            }
            // Always by whole pixels – this keeps rotated or scaled content on the grid as well
            dx = std::round(dx);
            dy = std::round(dy);
            next = core::Affine::translation(dx, dy) * m_dragStart;
            break;
        }
        case Drag::Rotate: {
            double angle = std::atan2(e.docY - m_pivot.y, e.docX - m_pivot.x) -
                           std::atan2(m_press.y - m_pivot.y, m_press.x - m_pivot.x);
            if (e.modifiers.shift) {
                constexpr double step = std::numbers::pi / 4; // Shift: 45° steps as in the original
                angle = std::round(angle / step) * step;
            }
            next = core::Affine::around(m_pivot, core::Affine::rotation(angle)) * m_dragStart;
            ctx.setCursor(rotateCursor(m_source, next, e.docX, e.docY));
            break;
        }
        case Drag::Scale: {
            const core::PointF local = m_dragStart.inverted().map({e.docX, e.docY});
            const double l0 = m_source.left();
            const double t0 = m_source.top();
            const double r0 = m_source.right();
            const double b0 = m_source.bottom();
            double l = l0;
            double t = t0;
            double r = r0;
            double b = b0;
            dragEdges(m_handle, local, l, t, r, b);
            const bool corner = m_handle % 2 == 0;
            if (e.modifiers.shift && corner) { // keep the aspect ratio
                const double sx = (r - l) / (r0 - l0);
                const double sy = (b - t) / (b0 - t0);
                const double s = std::max(std::abs(sx), std::abs(sy));
                const double nx = (sx < 0 ? -s : s) * (r0 - l0);
                const double ny = (sy < 0 ? -s : s) * (b0 - t0);
                if (m_handle == 0 || m_handle == 6) {
                    l = r - nx;
                } else {
                    r = l + nx;
                }
                if (m_handle == 0 || m_handle == 2) {
                    t = b - ny;
                } else {
                    b = t + ny;
                }
            }
            // At least one pixel; flipping by dragging past the edge is allowed.
            auto keep = [](double a, double& z) {
                if (std::abs(z - a) < 1) {
                    z = a + (z >= a ? 1 : -1);
                }
            };
            keep(l, r);
            keep(t, b);
            const double sx = (r - l) / (r0 - l0);
            const double sy = (b - t) / (b0 - t0);
            const core::Affine local2 = core::Affine::translation(l, t) * core::Affine::scaling(sx, sy) *
                                        core::Affine::translation(-l0, -t0);
            next = m_dragStart * local2;
            break;
        }
        case Drag::None:
            break;
        }
        if (m_drag != Drag::Rotate) {
            next = snapToPixels(next);
        }
        if (next == m_transform) {
            return;
        }
        m_transform = next;
        m_changed = !(m_transform == m_dragStart);
        const Guard guard(m_internal);
        render(*doc, ctx.settings());
        ctx.setOverlayFrame(frameFor(m_source, m_transform));
    }

    /// Moving and scaling snap to the pixel grid: without rotation, the edges of the mapped
    /// rectangle lie on whole pixels (at least 1 px). Rotated mappings stay unconstrained.
    [[nodiscard]] core::Affine snapToPixels(const core::Affine& t) const {
        if (t.b != 0 || t.c != 0 || m_source.isEmpty()) {
            return t;
        }
        auto snap = [](double scale, double offset, double lo, double hi, double& outScale, double& outOffset) {
            const double p0 = std::round(scale * lo + offset);
            double p1 = std::round(scale * hi + offset);
            if (std::abs(p1 - p0) < 1) {
                p1 = p0 + (scale >= 0 ? 1 : -1);
            }
            outScale = (p1 - p0) / (hi - lo);
            outOffset = p0 - outScale * lo;
        };
        core::Affine r = t;
        snap(t.a, t.tx, m_source.left(), m_source.right(), r.a, r.tx);
        snap(t.d, t.ty, m_source.top(), m_source.bottom(), r.d, r.ty);
        return r;
    }

    void pointerUp(ToolContext& ctx, const PointerEvent& e) override {
        if (m_drag == Drag::None || e.button != m_button) {
            return;
        }
        m_drag = Drag::None;
        const Guard guard(m_internal);
        if (m_changed) {
            const ToolInfo i = info();
            pushHistory(*ctx.document(), i.name, i.iconName);
        }
        rememberHistory(*ctx.document());
        showFrame(ctx);
    }

    bool beginPaste(ToolContext& ctx, core::ImageBuffer image, core::Point origin,
                    const std::string& historyName) override {
        core::Document* doc = ctx.document();
        if (!doc || m_drag != Drag::None || image.width() <= 0 || image.height() <= 0) {
            return false;
        }
        finish(ctx);
        const Guard guard(m_internal);
        m_transform = {};
        m_source = {origin.x, origin.y, image.width(), image.height()};
        captureBefore(*doc);
        if (!liftPasted(*doc, std::move(image))) {
            return false;
        }
        render(*doc, ctx.settings());
        pushHistory(*doc, historyName, "paste");
        m_floating = true;
        m_doc = doc;
        rememberHistory(*doc);
        showFrame(ctx);
        return true;
    }

    void cancel(ToolContext& ctx) override {
        if (m_drag == Drag::None) {
            return;
        }
        m_drag = Drag::None;
        const Guard guard(m_internal);
        if (m_changed) {
            m_transform = m_dragStart;
            render(*ctx.document(), ctx.settings());
        }
        showFrame(ctx);
    }

protected:
    enum class Drag { None, Move, Rotate, Scale };

    /// What would be lifted while nothing is lifted yet.
    [[nodiscard]] virtual core::Rect sourceRect(const core::Document& doc) const = 0;
    virtual void captureBefore(core::Document& doc) = 0;
    virtual void lift(core::Document& doc) = 0;
    virtual void render(core::Document& doc, const ToolSettings& settings) = 0;
    virtual void pushHistory(core::Document& doc, const std::string& name, const std::string& icon) = 0;
    /// Pasted image instead of lifted pixels; the layer underneath stays unchanged.
    virtual bool liftPasted(core::Document& /*doc*/, core::ImageBuffer /*image*/) { return false; }

    void finish(ToolContext& ctx) {
        m_floating = false;
        showFrame(ctx);
    }

    void rememberHistory(const core::Document& doc) {
        m_historyPosition = doc.history().position();
        m_historyCount = doc.history().count();
    }

    void showFrame(ToolContext& ctx) {
        core::Document* doc = ctx.document();
        if (m_floating) {
            ctx.setOverlayFrame(frameFor(m_source, m_transform));
            return;
        }
        const core::Rect r = doc ? sourceRect(*doc) : core::Rect{};
        ctx.setOverlayFrame(r.isEmpty() ? std::nullopt : std::optional(frameFor(r, {})));
    }

    void hover(ToolContext& ctx, const PointerEvent& e) {
        core::Document* doc = ctx.document();
        if (!doc) {
            return;
        }
        const core::Rect r = m_floating ? m_source : sourceRect(*doc);
        const core::Affine t = m_floating ? m_transform : core::Affine{};
        const int h = hitHandle(ctx, r, t, e);
        ctx.setCursor(h >= 0                        ? cursorForHandle(r, t, h)
                      : inRotateZone(ctx, r, t, e) ? rotateCursor(r, t, e.docX, e.docY)
                                                   : CursorShape::Move);
    }

    struct Guard {
        explicit Guard(bool& flag) : m_flag(flag), m_old(flag) { m_flag = true; }
        ~Guard() { m_flag = m_old; }
        Guard(const Guard&) = delete;
        Guard& operator=(const Guard&) = delete;
        bool& m_flag;
        bool m_old;
    };

    core::Rect m_source;
    core::Affine m_transform;

private:
    bool m_floating = false;
    bool m_internal = false;
    bool m_changed = false;
    core::Document* m_doc = nullptr;
    int m_historyPosition = -1;
    int m_historyCount = -1;
    Drag m_drag = Drag::None;
    int m_handle = -1;
    PointerButton m_button = PointerButton::None;
    core::PointF m_press;
    core::PointF m_pivot;
    core::Affine m_dragStart;
};

class MoveSelectionTool final : public TransformToolBase {
public:
    ToolInfo info() const override { return catalogInfo("move-selection"); }

protected:
    core::Rect sourceRect(const core::Document& doc) const override { return doc.selection().bounds(); }
    void captureBefore(core::Document& doc) override { m_before = doc.selection(); }
    void lift(core::Document& doc) override { m_base = doc.selection(); }
    void render(core::Document& doc, const ToolSettings& /*settings*/) override {
        doc.setSelection(core::transformSelection(m_base, m_transform, doc.bounds()));
    }
    void pushHistory(core::Document& doc, const std::string& name, const std::string& icon) override {
        core::Selection after = doc.selection();
        doc.setSelection(m_before);
        core::changeSelection(doc, std::move(after), name, icon);
    }

private:
    core::Selection m_base;
    core::Selection m_before;
};

/// Lifts the selected pixels, leaves transparency at the old position and drops them again
/// moved, rotated or scaled. Without a selection the whole layer is moved.
class MovePixelsTool final : public TransformToolBase {
public:
    ToolInfo info() const override { return catalogInfo("move-pixels"); }

protected:
    core::Rect sourceRect(const core::Document& doc) const override {
        return doc.selection().isEmpty() ? doc.bounds() : doc.selection().bounds().intersected(doc.bounds());
    }

    void captureBefore(core::Document& doc) override {
        m_layer = doc.activeLayerIndex();
        m_beforeTiles = doc.layer(m_layer).surface.snapshot();
        m_beforeSelection = doc.selection();
    }

    void lift(core::Document& doc) override {
        core::TiledSurface& surface = doc.layer(m_layer).surface;
        m_baseSelection = doc.selection();
        const core::Selection lifted = m_baseSelection.isEmpty() ? core::Selection::all(doc.size()) : m_baseSelection;
        m_pixels = core::readSurface(surface, m_source);
        // Unselected pixels in the rectangle are not part of the lifted content.
        if (!lifted.isRectangle()) {
            for (int y = 0; y < m_source.height; ++y) {
                for (int x = 0; x < m_source.width; ++x) {
                    if (!lifted.contains(m_source.x + x, m_source.y + y)) {
                        m_pixels.at(x, y) = core::ColorBgra::transparent();
                    }
                }
            }
        }
        const std::vector<core::ColorBgra> clear(static_cast<std::size_t>(m_source.width), core::ColorBgra::transparent());
        core::forEachEditableSpan(lifted, m_source, [&](int y, int x0, int x1) {
            surface.writeRect({x0, y, x1 - x0, 1}, clear.data(), x1 - x0);
        });
        m_cleared = surface.snapshot();
        m_lastArea = m_source;
    }

    void render(core::Document& doc, const ToolSettings& settings) override {
        core::TiledSurface& surface = doc.layer(m_layer).surface;
        const core::Rect area = core::mappedBounds(m_source, m_transform).intersected(doc.bounds());
        const core::Rect dirty = m_lastArea.united(area).intersected(doc.bounds());
        // Restore the affected tiles from the cleared state …
        for (int index = 0; index < surface.tileCount(); ++index) {
            if (!surface.tileRect(index).intersected(dirty).isEmpty()) {
                surface.setTileAt(index, m_cleared[static_cast<std::size_t>(index)]);
            }
        }
        // … and lay the mapped lifted content on top.
        core::drawTransformed(surface, doc.bounds(), m_pixels, {m_source.x, m_source.y}, m_transform,
                            settings.interpolation, settings.moveGammaCorrect);
        if (!m_baseSelection.isEmpty()) {
            doc.setSelection(core::transformSelection(m_baseSelection, m_transform, doc.bounds()));
        }
        doc.notifyPixelsChanged(m_layer, dirty);
        m_lastArea = area;
    }

    bool liftPasted(core::Document& doc, core::ImageBuffer image) override {
        core::TiledSurface& surface = doc.layer(m_layer).surface;
        m_pixels = std::move(image);
        m_baseSelection = core::Selection::fromRect(m_source);
        m_cleared = surface.snapshot(); // everything underneath stays as it is
        m_lastArea = m_source.intersected(doc.bounds());
        return true;
    }

    void pushHistory(core::Document& doc, const std::string& name, const std::string& icon) override {
        std::vector<std::unique_ptr<core::HistoryItem>> items;
        if (auto pixels =
                core::TileDiffHistoryItem::create(name, icon, m_layer, m_beforeTiles, doc.layer(m_layer).surface)) {
            items.push_back(std::move(pixels));
        }
        if (!(doc.selection() == m_beforeSelection)) {
            items.push_back(
                std::make_unique<core::SelectionHistoryItem>(name, icon, m_beforeSelection, doc.selection()));
        }
        if (!items.empty()) {
            doc.history().push(std::make_unique<core::CompoundHistoryItem>(name, icon, std::move(items)));
        }
    }

private:
    int m_layer = 0;
    std::vector<core::TilePtr> m_beforeTiles;
    std::vector<core::TilePtr> m_cleared;
    core::Selection m_beforeSelection;
    core::Selection m_baseSelection;
    core::Rect m_lastArea;
    core::ImageBuffer m_pixels;
};

} // namespace

std::unique_ptr<Tool> createRectangleSelectTool() { return std::make_unique<RectangleSelectTool>(); }
std::unique_ptr<Tool> createEllipseSelectTool() { return std::make_unique<EllipseSelectTool>(); }
std::unique_ptr<Tool> createLassoSelectTool() { return std::make_unique<LassoSelectTool>(); }
std::unique_ptr<Tool> createMagicWandTool() { return std::make_unique<MagicWandTool>(); }
std::unique_ptr<Tool> createMoveSelectionTool() { return std::make_unique<MoveSelectionTool>(); }
std::unique_ptr<Tool> createMovePixelsTool() { return std::make_unique<MovePixelsTool>(); }

} // namespace zen::tools
