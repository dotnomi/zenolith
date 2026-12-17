// SPDX-License-Identifier: GPL-3.0-or-later
// Painting tools of phase 2: Paint Bucket (TOOL-09), Paintbrush (TOOL-11), Eraser (TOOL-12),
// Pencil (TOOL-13), Color Picker (TOOL-14).
#include <zen/core/Compositor.h>
#include <zen/core/Raster.h>
#include <zen/core/TileDiffHistoryItem.h>
#include <zen/tools/ToolRegistry.h>

#include <cmath>
#include <memory>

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
                                                            blend(ctx));
        m_lastX = e.docX;
        m_lastY = e.docY;
        paint(ctx, e.docX, e.docY, e.docX, e.docY);
        flush(ctx);
    }

    void pointerMove(ToolContext& ctx, const PointerEvent& e) override {
        if (!m_stroke) {
            return;
        }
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
    [[nodiscard]] virtual core::PaintBlend blend(ToolContext& ctx) const { return ctx.settings().blend; }
    [[nodiscard]] virtual core::ColorBgra strokeColor(ToolContext& ctx, PointerButton b) const {
        return colorFor(ctx, b);
    }

    core::StrokeRasterizer& stroke() { return *m_stroke; }

private:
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
    void paint(ToolContext& ctx, double x0, double y0, double x1, double y1) override {
        stroke().addSegment(x0, y0, x1, y1, ctx.settings().brush());
    }
};

class EraserTool final : public StrokeTool {
public:
    ToolInfo info() const override { return catalogInfo("eraser"); }
    double brushPreviewDiameter(const ToolSettings& s) const override { return s.brushWidth; }

protected:
    void paint(ToolContext& ctx, double x0, double y0, double x1, double y1) override {
        stroke().addSegment(x0, y0, x1, y1, ctx.settings().brush());
    }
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

class PaintBucketTool final : public Tool {
public:
    ToolInfo info() const override { return catalogInfo("paint-bucket"); }
    void activate(ToolContext& ctx) override { ctx.setCursor(CursorShape::Crosshair); }

    void pointerDown(ToolContext& ctx, const PointerEvent& e) override {
        core::Document* doc = ctx.document();
        const core::Point seed{int(std::floor(e.docX)), int(std::floor(e.docY))};
        if (!doc || !isPaintButton(e.button) || !doc->bounds().contains(seed)) {
            return;
        }
        const ToolSettings& s = ctx.settings();
        const auto pixels = readSource(*doc, s.sampling, doc->bounds());
        auto mask = core::floodMask(pixels, doc->size(), seed, s.tolerance / 100.0, s.floodMode);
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
        const int layer = doc->activeLayerIndex();
        core::TiledSurface& surface = doc->layer(layer).surface;
        const auto before = surface.snapshot();
        const core::Rect dirty = core::fillMask(surface, mask, colorFor(ctx, e.button), s.blend);
        if (dirty.isEmpty()) {
            return;
        }
        doc->notifyPixelsChanged(layer, dirty);
        const ToolInfo i = info();
        if (auto item = core::TileDiffHistoryItem::create(i.name, i.iconName, layer, before, surface)) {
            doc->history().push(std::move(item));
        }
    }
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
    void pointerUp(ToolContext& /*ctx*/, const PointerEvent& /*e*/) override { m_button = PointerButton::None; }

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
std::unique_ptr<Tool> createPaintBucketTool() { return std::make_unique<PaintBucketTool>(); }
std::unique_ptr<Tool> createColorPickerTool() { return std::make_unique<ColorPickerTool>(); }

} // namespace zen::tools
