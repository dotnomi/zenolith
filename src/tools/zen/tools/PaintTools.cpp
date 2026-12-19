// SPDX-License-Identifier: GPL-3.0-or-later
// Painting tools: Paint Bucket (TOOL-09), Paintbrush (TOOL-11), Eraser (TOOL-12), Pencil (TOOL-13),
// Color Picker (TOOL-14), Clone Stamp (TOOL-15), Recolor (TOOL-16).
#include <zen/core/Compositor.h>
#include <zen/core/Hatch.h>
#include <zen/core/Raster.h>
#include <zen/core/TileDiffHistoryItem.h>
#include <zen/tools/ToolRegistry.h>

#include <algorithm>
#include <cmath>
#include <memory>
#include <optional>

namespace zen::tools {

namespace {

bool isPaintButton(PointerButton b) { return b == PointerButton::Left || b == PointerButton::Right; }

core::ColorBgra colorFor(ToolContext& ctx, PointerButton b) {
    return b == PointerButton::Right ? ctx.secondaryColor() : ctx.primaryColor();
}

/// Common base for tools that draw a stroke.
class StrokeTool : public Tool {
public:
    void activate(ToolContext& ctx) override { ctx.setCursor(CursorShape::Crosshair); }
    void deactivate(ToolContext& ctx) override { finish(ctx); }

    void pointerDown(ToolContext& ctx, const PointerEvent& e) override {
        core::Document* doc = ctx.document();
        if (!doc || m_stroke || !isPaintButton(e.button)) {
            return;
        }
        m_button = e.button;
        m_stroke = std::make_unique<core::StrokeRasterizer>(*doc, doc->activeLayerIndex(), strokeColor(ctx, e.button),
                                                            blend(ctx), ctx.settings().blendMode);
        if (!configure(ctx, e)) {
            m_stroke.reset();
            return;
        }
        m_lastX = e.docX;
        m_lastY = e.docY;
        m_pressure = e.pressure;
        m_untilNextDab = 0;
        paint(ctx, e.docX, e.docY, e.docX, e.docY);
        flush(ctx);
    }

    void pointerMove(ToolContext& ctx, const PointerEvent& e) override {
        if (!m_stroke) {
            return;
        }
        m_pressure = e.pressure;
        paint(ctx, m_lastX, m_lastY, e.docX, e.docY);
        m_lastX = e.docX;
        m_lastY = e.docY;
        flush(ctx);
    }

    void pointerUp(ToolContext& ctx, const PointerEvent& e) override {
        if (m_stroke && e.button == m_button) {
            finish(ctx);
        }
    }

    void cancel(ToolContext& ctx) override {
        if (!m_stroke) {
            return;
        }
        m_stroke->revert();
        flush(ctx);
        m_stroke.reset();
    }

protected:
    virtual void paint(ToolContext& ctx, double x0, double y0, double x1, double y1) = 0;
    /// After the stroke is created (e.g. custom pixel computation); false = do not start a stroke.
    virtual bool configure(ToolContext& /*ctx*/, const PointerEvent& /*e*/) { return true; }
    [[nodiscard]] bool stroking() const { return m_stroke != nullptr; }
    [[nodiscard]] virtual core::PaintBlend blend(ToolContext& ctx) const { return ctx.settings().blend; }
    [[nodiscard]] virtual core::ColorBgra strokeColor(ToolContext& ctx, PointerButton b) const {
        return colorFor(ctx, b);
    }

    core::StrokeRasterizer& stroke() { return *m_stroke; }

    /// Brush with pen pressure: width proportional to pressure, at least 1 px (LNX-06) ⚠︎
    /// (original: pressure affects the brush width; response curve not measured).
    [[nodiscard]] core::BrushShape pressureBrush(ToolContext& ctx) const {
        core::BrushShape b = ctx.settings().brush();
        if (ctx.settings().pressure && m_pressure < 1.0) {
            b.width = std::max(1.0, b.width * std::clamp(m_pressure, 0.0, 1.0));
        }
        return b;
    }

    /// "Spacing": dabs at intervals (percent of the brush size) along the path; coverage
    /// accumulates as a maximum, so small spacings produce a continuous stroke.
    /// ⚠︎ Dab distribution not measured against the original.
    void dabs(ToolContext& ctx, double x0, double y0, double x1, double y1) {
        const core::BrushShape brush = pressureBrush(ctx);
        const double step = std::max(0.5, brush.width * ctx.settings().brushSpacing / 100.0);
        const double length = std::hypot(x1 - x0, y1 - y0);
        double t = m_untilNextDab;
        for (; t <= length; t += step) {
            const double f = length > 0 ? t / length : 0;
            const double x = x0 + (x1 - x0) * f;
            const double y = y0 + (y1 - y0) * f;
            stroke().addSegment(x, y, x, y, brush);
        }
        m_untilNextDab = t - length;
    }

private:
    double m_pressure = 1.0;
    double m_untilNextDab = 0;
    void flush(ToolContext& ctx) {
        const core::Rect dirty = m_stroke->takeDirtyRect();
        if (!dirty.isEmpty()) {
            ctx.document()->notifyPixelsChanged(m_stroke->layerIndex(), dirty);
        }
    }

    void finish(ToolContext& ctx) {
        if (!m_stroke) {
            return;
        }
        core::Document* doc = ctx.document();
        const int layer = m_stroke->layerIndex();
        const ToolInfo i = info();
        if (auto item = core::TileDiffHistoryItem::create(i.name, i.iconName, layer, m_stroke->before(),
                                                          doc->layer(layer).surface)) {
            doc->history().push(std::move(item));
        }
        m_stroke.reset();
    }

    std::unique_ptr<core::StrokeRasterizer> m_stroke;
    PointerButton m_button = PointerButton::None;
    double m_lastX = 0;
    double m_lastY = 0;
};

class PaintbrushTool final : public StrokeTool {
public:
    ToolInfo info() const override { return catalogInfo("paintbrush"); }
    double brushPreviewDiameter(const ToolSettings& s) const override { return s.brushWidth; }

protected:
    bool configure(ToolContext& ctx, const PointerEvent& e) override {
        // OPT-04: hatch from the stroke color (foreground) and the other color (background)
        const bool right = e.button == PointerButton::Right;
        stroke().setFill({ctx.settings().fillHatch, right ? ctx.secondaryColor() : ctx.primaryColor(),
                          right ? ctx.primaryColor() : ctx.secondaryColor()});
        return true;
    }
    void paint(ToolContext& ctx, double x0, double y0, double x1, double y1) override { dabs(ctx, x0, y0, x1, y1); }
};

class EraserTool final : public StrokeTool {
public:
    ToolInfo info() const override { return catalogInfo("eraser"); }
    double brushPreviewDiameter(const ToolSettings& s) const override { return s.brushWidth; }

protected:
    bool configure(ToolContext& ctx, const PointerEvent& /*e*/) override {
        // Fill pattern for the eraser (option as in the original 5.2): erases only the foreground
        // dots of the hatch ⚠︎ effect not verified against the original
        if (const int hatch = ctx.settings().fillHatch; hatch > 0) {
            stroke().setPixelPainter([hatch](int x, int y, core::ColorBgra base, std::uint8_t coverage) {
                const auto c = std::uint8_t((coverage * core::hatchCoverage(hatch, x, y) + 127) / 255);
                return core::applyPaint(base, core::ColorBgra::transparent(), c, core::PaintBlend::Erase);
            });
        }
        return true;
    }
    void paint(ToolContext& ctx, double x0, double y0, double x1, double y1) override { dabs(ctx, x0, y0, x1, y1); }
    core::PaintBlend blend(ToolContext& /*ctx*/) const override { return core::PaintBlend::Erase; }
};

class PencilTool final : public StrokeTool {
public:
    ToolInfo info() const override { return catalogInfo("pencil"); }

protected:
    void paint(ToolContext& /*ctx*/, double x0, double y0, double x1, double y1) override {
        stroke().addPixelLine(int(std::floor(x0)), int(std::floor(y0)), int(std::floor(x1)), int(std::floor(y1)));
    }
};

/// Pixels of a source (layer or whole image) within `rect`.
std::vector<core::ColorBgra> readSource(const core::Document& doc, SampleSource source, const core::Rect& rect) {
    std::vector<core::ColorBgra> pixels(static_cast<std::size_t>(rect.width) * static_cast<std::size_t>(rect.height));
    if (source == SampleSource::Image) {
        core::compositeRect(doc, rect, pixels.data(), rect.width);
    } else {
        doc.layer(doc.activeLayerIndex()).surface.readRect(rect, pixels.data(), rect.width);
    }
    return pixels;
}

/// Clone Stamp: Ctrl+click sets the source; the first stroke after that fixes the offset,
/// which is kept for further strokes (aligned ⚠︎). The source layer is read as it was at the
/// start of the stroke, so copied content does not repeat itself.
class CloneStampTool final : public StrokeTool {
public:
    ToolInfo info() const override { return catalogInfo("clone-stamp"); }
    double brushPreviewDiameter(const ToolSettings& s) const override { return s.brushWidth; }

    void pointerDown(ToolContext& ctx, const PointerEvent& e) override {
        core::Document* doc = ctx.document();
        if (!doc) {
            return;
        }
        if (e.modifiers.ctrl && e.button == PointerButton::Left && !stroking()) {
            m_source = core::PointF{e.docX, e.docY};
            m_sourceLayer = doc->activeLayerIndex();
            m_offset.reset();
            m_doc = doc;
            showMarker(ctx, e);
            return;
        }
        if (!m_source || m_doc != doc) {
            return; // set the source first
        }
        StrokeTool::pointerDown(ctx, e);
    }

    void pointerMove(ToolContext& ctx, const PointerEvent& e) override {
        StrokeTool::pointerMove(ctx, e);
        if (m_source && m_doc == ctx.document()) {
            showMarker(ctx, e);
        }
    }

    void deactivate(ToolContext& ctx) override {
        StrokeTool::deactivate(ctx);
        ctx.setOverlayHandles(std::nullopt);
    }

protected:
    bool configure(ToolContext& ctx, const PointerEvent& e) override {
        core::Document* doc = ctx.document();
        if (!m_offset) {
            m_offset = core::PointF{e.docX - m_source->x, e.docY - m_source->y};
        }
        const int srcLayer = std::min(m_sourceLayer, doc->layerCount() - 1);
        const core::TiledSurface& src = doc->layer(srcLayer).surface;
        auto tiles = std::make_shared<std::vector<core::TilePtr>>(src.snapshot());
        const int tilesX = src.tilesX();
        const int width = src.width();
        const int height = src.height();
        const int dx = int(std::lround(m_offset->x));
        const int dy = int(std::lround(m_offset->y));
        const core::PaintBlend blend = ctx.settings().blend;
        const core::BlendMode mode = ctx.settings().blendMode;
        stroke().setPixelPainter([tiles, tilesX, width, height, dx, dy, blend, mode](int x, int y, core::ColorBgra base,
                                                                                     std::uint8_t coverage) {
            const int sx = x - dx;
            const int sy = y - dy;
            if (sx < 0 || sy < 0 || sx >= width || sy >= height) {
                return base;
            }
            const int tx = sx / core::kTileSize;
            const int ty = sy / core::kTileSize;
            const core::TilePtr& tile = (*tiles)[std::size_t(ty * tilesX + tx)];
            const core::ColorBgra c = tile ? tile->row(sy - ty * core::kTileSize)[sx - tx * core::kTileSize]
                                           : core::ColorBgra::transparent();
            return core::applyPaint(base, c, coverage, blend, mode);
        });
        return true;
    }

    void paint(ToolContext& ctx, double x0, double y0, double x1, double y1) override { dabs(ctx, x0, y0, x1, y1); }

private:
    void showMarker(ToolContext& ctx, const PointerEvent& e) {
        OverlayHandles h;
        h.points = {m_offset ? core::PointF{e.docX - m_offset->x, e.docY - m_offset->y} : *m_source};
        ctx.setOverlayHandles(h);
    }

    std::optional<core::PointF> m_source;
    std::optional<core::PointF> m_offset;
    int m_sourceLayer = 0;
    const core::Document* m_doc = nullptr;
};

/// Recolor: under the brush, replaces the sampled color (once under the start point, or the
/// respective other color) with the primary or secondary color, see core::recolorPixel.
class RecolorTool final : public StrokeTool {
public:
    ToolInfo info() const override { return catalogInfo("recolor"); }
    double brushPreviewDiameter(const ToolSettings& s) const override { return s.brushWidth; }

protected:
    bool configure(ToolContext& ctx, const PointerEvent& e) override {
        const ToolSettings& s = ctx.settings();
        const bool right = e.button == PointerButton::Right;
        const core::ColorBgra replacement = right ? ctx.secondaryColor() : ctx.primaryColor();
        const core::ColorBgra sample =
            s.recolorSampleSecondary ? (right ? ctx.primaryColor() : ctx.secondaryColor())
                                     : stroke().beforePixel(int(std::floor(e.docX)), int(std::floor(e.docY)));
        const double tolerance = s.tolerance / 100.0;
        const bool premultiplied = s.tolerancePremultiplied;
        stroke().setPixelPainter([=](int, int, core::ColorBgra base, std::uint8_t coverage) {
            return core::recolorPixel(base, sample, replacement, tolerance, premultiplied, coverage);
        });
        return true;
    }

    void paint(ToolContext& ctx, double x0, double y0, double x1, double y1) override { dabs(ctx, x0, y0, x1, y1); }
};

/// Paint Bucket (TOOL-09). As in the original 5.2, the fill stays editable: options and colors
/// take effect immediately, the start point can be moved by its handle; Enter, "Finish", a
/// click elsewhere or switching tools finishes it ("Finish Paint Bucket").
class PaintBucketTool final : public Tool {
public:
    ToolInfo info() const override { return catalogInfo("paint-bucket"); }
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
        if (!doc || m_dragging || !isPaintButton(e.button)) {
            return;
        }
        if (m_editing && !stillValid(ctx)) {
            drop(ctx);
        }
        if (m_editing && e.button == PointerButton::Left && hitHandle(ctx, e)) {
            m_dragging = true;
            m_stepBefore = surface(ctx).snapshot();
            return;
        }
        const core::Point seed{int(std::floor(e.docX)), int(std::floor(e.docY))};
        if (!doc->bounds().contains(seed)) {
            return;
        }
        if (m_editing) {
            finish(ctx); // click elsewhere: finish and fill anew
        }
        m_layer = doc->activeLayerIndex();
        m_before = doc->layer(m_layer).surface.snapshot();
        m_stepBefore = m_before;
        m_seed = seed;
        m_right = e.button == PointerButton::Right;
        m_state = stateFrom(ctx);
        if (!render(ctx)) {
            m_before.clear();
            m_stepBefore.clear();
            return;
        }
        m_editing = true;
        pushStep(ctx, "Paint Bucket");
        updateOverlay(ctx);
    }

    void pointerMove(ToolContext& ctx, const PointerEvent& e) override {
        if (!m_editing) {
            return;
        }
        if (!m_dragging) {
            const bool hot = hitHandle(ctx, e);
            ctx.setCursor(hot ? CursorShape::Move : CursorShape::Crosshair);
            if (hot != m_hot) {
                m_hot = hot;
                updateOverlay(ctx);
            }
            return;
        }
        const core::Point seed{int(std::floor(e.docX)), int(std::floor(e.docY))};
        if (seed != m_seed && ctx.document()->bounds().contains(seed)) {
            m_seed = seed;
            render(ctx);
            updateOverlay(ctx);
        }
    }

    void pointerUp(ToolContext& ctx, const PointerEvent& /*e*/) override {
        if (m_dragging) {
            m_dragging = false;
            pushStep(ctx, "Move Origin");
        }
    }

    void settingsChanged(ToolContext& ctx) override {
        if (!m_editing || m_dragging || !stillValid(ctx)) {
            return;
        }
        const State next = stateFrom(ctx);
        if (next == m_state) {
            return;
        }
        const char* name = stepName(m_state, next);
        m_state = next;
        m_stepBefore = surface(ctx).snapshot();
        render(ctx);
        pushStep(ctx, name);
    }

private:
    /// Everything that determines the fill (except the start point).
    struct State {
        int tolerance = 0;
        bool premultiplied = true;
        core::FloodMode mode = core::FloodMode::Contiguous;
        SampleSource sampling = SampleSource::Layer;
        core::PaintBlend blend = core::PaintBlend::Normal;
        core::BlendMode blendMode = core::BlendMode::Normal;
        int hatch = 0;
        core::ColorBgra color, other;
        bool operator==(const State&) const = default;
    };

    State stateFrom(ToolContext& ctx) const {
        const ToolSettings& s = ctx.settings();
        return {s.tolerance,
                s.tolerancePremultiplied,
                s.floodMode,
                s.sampling,
                s.blend,
                s.blendMode,
                s.fillHatch,
                m_right ? ctx.secondaryColor() : ctx.primaryColor(),
                m_right ? ctx.primaryColor() : ctx.secondaryColor()};
    }

    core::TiledSurface& surface(ToolContext& ctx) { return ctx.document()->layer(m_layer).surface; }

    bool stillValid(ToolContext& ctx) const {
        const core::Document* doc = ctx.document();
        return doc && doc == m_doc && m_layer < doc->layerCount() && doc->activeLayerIndex() == m_layer &&
               doc->history().position() == m_historyPosition && doc->history().count() == m_historyCount;
    }

    bool hitHandle(ToolContext& ctx, const PointerEvent& e) const {
        const double r = 8.0 / std::max(ctx.scale(), 1e-6);
        return std::hypot(e.docX - (m_seed.x + 0.5), e.docY - (m_seed.y + 0.5)) <= r;
    }

    /// Refills starting from m_before; false = nothing filled.
    bool render(ToolContext& ctx) {
        core::Document* doc = ctx.document();
        core::TiledSurface& target = surface(ctx);
        core::Rect dirty;
        for (int i = 0; i < int(m_before.size()); ++i) { // revert the previous fill
            if (target.tileAt(i) != m_before[std::size_t(i)]) {
                target.setTileAt(i, m_before[std::size_t(i)]);
                dirty = doc->bounds();
            }
        }
        const auto pixels = readSource(*doc, m_state.sampling, doc->bounds());
        auto mask = core::floodMask(pixels, doc->size(), m_seed, m_state.tolerance / 100.0, m_state.mode,
                                    m_state.premultiplied);
        // Only the inside of the selection is filled.
        if (const core::Selection& sel = doc->selection(); !sel.isEmpty()) {
            for (int y = 0; y < doc->size().height; ++y) {
                std::uint8_t* row = mask.data() + static_cast<std::size_t>(y) * static_cast<std::size_t>(doc->size().width);
                int x = 0;
                for (const core::Span& span : sel.row(y)) {
                    for (; x < std::min(span.x0, doc->size().width); ++x) {
                        row[x] = 0;
                    }
                    x = std::max(x, span.x1);
                }
                for (; x < doc->size().width; ++x) {
                    row[x] = 0;
                }
            }
        }
        const core::Rect filled = core::fillMask(target, mask, m_state.color, m_state.blend, m_state.blendMode,
                                                 {m_state.hatch, m_state.color, m_state.other});
        if (!filled.isEmpty()) {
            dirty = dirty.isEmpty() ? filled : doc->bounds();
        }
        if (!dirty.isEmpty()) {
            doc->notifyPixelsChanged(m_layer, dirty);
        }
        return !filled.isEmpty();
    }

    /// History name of the editing step as in the original (tolerance, fill, color, fill mode observed; rest ⚠︎).
    static const char* stepName(const State& a, const State& b) {
        if (a.tolerance != b.tolerance || a.premultiplied != b.premultiplied) {
            return "Change Tolerance";
        }
        if (a.hatch != b.hatch) {
            return "Change Fill";
        }
        if (a.color != b.color || a.other != b.other) {
            return "Change Color";
        }
        if (a.mode != b.mode) {
            return "Change Flood Mode";
        }
        if (a.sampling != b.sampling) {
            return "Change Sampling";
        }
        return "Change Blend Mode";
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
        ctx.setOverlayHandles(OverlayHandles{{{m_seed.x + 0.5, m_seed.y + 0.5}}, false, m_hot ? 0 : -1});
    }

    void finish(ToolContext& ctx) {
        if (m_dragging) {
            m_dragging = false;
            pushStep(ctx, "Move Origin");
        }
        if (m_editing && stillValid(ctx)) {
            ctx.document()->history().push(
                std::make_unique<core::MarkerHistoryItem>("Finish Paint Bucket", info().iconName));
        }
        drop(ctx);
    }

    void drop(ToolContext& ctx) {
        m_editing = false;
        m_dragging = false;
        m_hot = false;
        m_before.clear();
        m_stepBefore.clear();
        ctx.setOverlayHandles(std::nullopt);
        ctx.setCursor(CursorShape::Crosshair);
    }

    bool m_editing = false;
    bool m_dragging = false;
    bool m_hot = false;
    bool m_right = false;
    int m_layer = 0;
    core::Point m_seed;
    State m_state;
    std::vector<core::TilePtr> m_before;
    std::vector<core::TilePtr> m_stepBefore;
    const core::Document* m_doc = nullptr;
    int m_historyPosition = -1;
    int m_historyCount = -1;
};

class ColorPickerTool final : public Tool {
public:
    ToolInfo info() const override { return catalogInfo("color-picker"); }
    void activate(ToolContext& ctx) override { ctx.setCursor(CursorShape::Crosshair); }

    void pointerDown(ToolContext& ctx, const PointerEvent& e) override {
        if (isPaintButton(e.button)) {
            m_button = e.button;
            pick(ctx, e);
        }
    }
    void pointerMove(ToolContext& ctx, const PointerEvent& e) override {
        if (m_button != PointerButton::None) {
            pick(ctx, e);
        }
    }
    void pointerUp(ToolContext& ctx, const PointerEvent& /*e*/) override {
        if (m_button == PointerButton::None) {
            return;
        }
        m_button = PointerButton::None;
        switch (ctx.settings().pickerAfter) {
        case PickerAfter::Keep:
            break;
        case PickerAfter::PreviousTool:
            ctx.requestTool({});
            break;
        case PickerAfter::Pencil:
            ctx.requestTool("pencil");
            break;
        }
    }

private:
    void pick(ToolContext& ctx, const PointerEvent& e) {
        const core::Document* doc = ctx.document();
        if (!doc) {
            return;
        }
        const core::Point center{int(std::floor(e.docX)), int(std::floor(e.docY))};
        if (!doc->bounds().contains(center)) {
            return;
        }
        const int size = std::max(1, ctx.settings().pickerSize);
        const int half = size / 2;
        const core::Rect area =
            core::Rect{center.x - half, center.y - half, 2 * half + 1, 2 * half + 1}.intersected(doc->bounds());
        const auto pixels = readSource(*doc, ctx.settings().sampling, area);
        const core::ColorBgra c =
            core::sampleAverage(pixels, area.size(), {center.x - area.x, center.y - area.y}, size);
        if (m_button == PointerButton::Right) {
            ctx.setSecondaryColor(c);
        } else {
            ctx.setPrimaryColor(c);
        }
    }

    PointerButton m_button = PointerButton::None;
};

} // namespace

std::unique_ptr<Tool> createPaintbrushTool() { return std::make_unique<PaintbrushTool>(); }
std::unique_ptr<Tool> createEraserTool() { return std::make_unique<EraserTool>(); }
std::unique_ptr<Tool> createPencilTool() { return std::make_unique<PencilTool>(); }
std::unique_ptr<Tool> createCloneStampTool() { return std::make_unique<CloneStampTool>(); }
std::unique_ptr<Tool> createRecolorTool() { return std::make_unique<RecolorTool>(); }
std::unique_ptr<Tool> createPaintBucketTool() { return std::make_unique<PaintBucketTool>(); }
std::unique_ptr<Tool> createColorPickerTool() { return std::make_unique<ColorPickerTool>(); }

} // namespace zen::tools
