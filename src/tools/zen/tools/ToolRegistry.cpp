// SPDX-License-Identifier: GPL-3.0-or-later
#include <zen/tools/ToolRegistry.h>

#include <algorithm>
#include <cctype>

namespace zen::tools {

namespace {
std::vector<ToolInfo>& catalogWithExtras() {
    static std::vector<ToolInfo> catalog;
    return catalog;
}
} // namespace

const std::vector<ToolInfo>& toolCatalog() {
    const std::vector<ToolInfo>& all = catalogWithExtras();
    return all.empty() ? builtinToolCatalog() : all;
}

void setExtraTools(std::vector<ToolInfo> extra) {
    std::vector<ToolInfo>& all = catalogWithExtras();
    all.clear();
    if (!extra.empty()) {
        all = builtinToolCatalog();
        all.insert(all.end(), extra.begin(), extra.end());
    }
}

const std::vector<ToolInfo>& builtinToolCatalog() {
    // Order, keys and groups as in the original.
    static const std::vector<ToolInfo> kCatalog = {
        {"rectangle-select", "TOOL-01", "Rectangle Select", "rectSelect", 'S',
         "Click and drag to draw a rectangular selection.", {ToolOption::SelectionMode, ToolOption::SelectionSize}},
        {"move-pixels", "TOOL-02", "Move Selected Pixels", "movePixels", 'M',
         "Drag to move, right-drag to rotate, drag the handles to scale. Press Enter to finish.",
         {ToolOption::Interpolation, ToolOption::GammaMode, ToolOption::Finish}},
        {"lasso-select", "TOOL-03", "Lasso Select", "lasso", 'S', "Drag to draw a freeform selection.", {ToolOption::SelectionMode}},
        {"move-selection", "TOOL-04", "Move Selection", "moveSelection", 'M',
         "Drag to move the selection outline, right-drag to rotate, drag the handles to scale.", {ToolOption::Finish}},
        {"ellipse-select", "TOOL-05", "Ellipse Select", "ellipseSelect", 'S',
         "Click and drag to draw an elliptical selection.", {ToolOption::SelectionMode, ToolOption::SelectionSize}},
        {"zoom", "TOOL-06", "Zoom", "zoom", 'Z',
         "Left click to zoom in, right click to zoom out, drag a rectangle to zoom to that area."},
        {"magic-wand", "TOOL-07", "Magic Wand", "magicWand", 'S', "Click to select an area of similar color.", {ToolOption::SelectionMode, ToolOption::FloodMode, ToolOption::Tolerance, ToolOption::Sampling}},
        {"pan", "TOOL-08", "Pan", "pan", 'H',
         "Drag to pan the view. Also available by holding the space bar."},
        {"paint-bucket", "TOOL-09", "Paint Bucket", "bucket", 'F', "Click to fill an area with the primary color.", {ToolOption::FloodMode, ToolOption::FillPattern, ToolOption::Tolerance, ToolOption::ToleranceAlphaMode, ToolOption::Sampling, ToolOption::Blend, ToolOption::Finish}},
        {"gradient", "TOOL-10", "Gradient", "gradient", 'G',
         "Drag to draw a gradient, Shift snaps the angle. Right-click a point to swap the colors.",
         {ToolOption::GradientType, ToolOption::GradientMode, ToolOption::GradientRepeat, ToolOption::Antialias,
          ToolOption::Blend, ToolOption::Finish}},
        {"paintbrush", "TOOL-11", "Paintbrush", "paintbrush", 'B',
         "Left click to draw with the primary color, right click to draw with the secondary color.", {ToolOption::BrushWidth, ToolOption::Hardness, ToolOption::Spacing, ToolOption::FillPattern, ToolOption::Pressure, ToolOption::Antialias, ToolOption::Blend}},
        {"eraser", "TOOL-12", "Eraser", "eraser", 'E', "Drag to make pixels transparent.", {ToolOption::BrushWidth, ToolOption::Hardness, ToolOption::Spacing, ToolOption::FillPattern, ToolOption::Pressure, ToolOption::Antialias}},
        {"pencil", "TOOL-13", "Pencil", "pencil", 'P', "Draws single pixels without antialiasing.", {ToolOption::Blend}},
        {"color-picker", "TOOL-14", "Color Picker", "colorPicker", 'K',
         "Left click to set the primary color, right click to set the secondary color.", {ToolOption::Sampling, ToolOption::PickerSize, ToolOption::PickerAfter}},
        {"clone-stamp", "TOOL-15", "Clone Stamp", "cloneStamp", 'L',
         "Ctrl+click to set the source, then paint.", {ToolOption::BrushWidth, ToolOption::Hardness, ToolOption::Spacing, ToolOption::Pressure, ToolOption::Antialias, ToolOption::Blend}},
        {"recolor", "TOOL-16", "Recolor", "recolor", 'R',
         "Left click to replace the sampled color with the primary color, right click with the secondary color.",
         {ToolOption::BrushWidth, ToolOption::Hardness, ToolOption::Spacing, ToolOption::Tolerance,
          ToolOption::ToleranceAlphaMode, ToolOption::RecolorSampling, ToolOption::Pressure, ToolOption::Antialias}},
        {"text", "TOOL-17", "Text", "text", 'T',
         "Click and type to add text. Drag the handle to move the text.",
         {ToolOption::Font, ToolOption::FontSize, ToolOption::FontStyle, ToolOption::TextRenderMode,
          ToolOption::TextAlign, ToolOption::Antialias, ToolOption::Blend, ToolOption::Finish}},
        {"line-curve", "TOOL-18", "Line/Curve", "lineCurve", 'O',
         "Drag to draw a line; drag its points to bend it into a curve. Press Enter to finish.",
         {ToolOption::CurveType, ToolOption::BrushWidth, ToolOption::LineStyle, ToolOption::FillPattern, ToolOption::Antialias,
          ToolOption::Blend, ToolOption::Finish}},
        {"shapes", "TOOL-19", "Shapes", "shapes", 'O',
         "Drag to draw the shape. Shift: equal sides, Alt: from the center. Press Enter to finish.",
         {ToolOption::ShapeKind, ToolOption::ShapeDrawType, ToolOption::BrushWidth, ToolOption::DashStyle,
          ToolOption::FillPattern, ToolOption::Antialias, ToolOption::Blend, ToolOption::Finish}},
    };
    return kCatalog;
}

const ToolInfo& catalogInfo(std::string_view id) {
    for (const ToolInfo& info : toolCatalog()) {
        if (info.id == id) {
            return info;
        }
    }
    return toolCatalog().front();
}

void ToolRegistry::add(std::unique_ptr<Tool> tool) { m_tools.push_back(std::move(tool)); }

Tool* ToolRegistry::byId(std::string_view id) const {
    for (const auto& t : m_tools) {
        if (t->info().id == id) {
            return t.get();
        }
    }
    return nullptr;
}

Tool* ToolRegistry::nextForKey(char key, const Tool* current) const {
    key = static_cast<char>(std::toupper(static_cast<unsigned char>(key)));
    std::vector<Tool*> group;
    for (const ToolInfo& info : toolCatalog()) {
        if (info.shortcutKey == key) {
            if (Tool* t = byId(info.id)) {
                group.push_back(t);
            }
        }
    }
    if (group.empty()) {
        return nullptr;
    }
    const auto it = std::ranges::find(group, current);
    if (it == group.end() || std::next(it) == group.end()) {
        return group.front();
    }
    return *std::next(it);
}

ToolRegistry ToolRegistry::createDefault() {
    ToolRegistry registry;
    registry.add(createZoomTool());
    registry.add(createPanTool());
    registry.add(createRectangleSelectTool());
    registry.add(createEllipseSelectTool());
    registry.add(createLassoSelectTool());
    registry.add(createMagicWandTool());
    registry.add(createMoveSelectionTool());
    registry.add(createMovePixelsTool());
    registry.add(createPaintBucketTool());
    registry.add(createGradientTool());
    registry.add(createPaintbrushTool());
    registry.add(createEraserTool());
    registry.add(createPencilTool());
    registry.add(createColorPickerTool());
    registry.add(createLineCurveTool());
    registry.add(createShapesTool());
    registry.add(createTextTool());
    registry.add(createCloneStampTool());
    registry.add(createRecolorTool());
    return registry;
}

} // namespace zen::tools
