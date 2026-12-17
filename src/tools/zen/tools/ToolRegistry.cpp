// SPDX-License-Identifier: GPL-3.0-or-later
#include <zen/tools/ToolRegistry.h>

#include <algorithm>
#include <cctype>

namespace zen::tools {

const std::vector<ToolInfo>& toolCatalog() {
    // Order, keys and groups as in the original.
    static const std::vector<ToolInfo> kCatalog = {
        {"rectangle-select", "TOOL-01", "Rectangle Select", "rectSelect", 'S',
         "Click and drag to draw a rectangular selection."},
        {"move-pixels", "TOOL-02", "Move Selected Pixels", "movePixels", 'M',
         "Drag to move the selected pixels."},
        {"lasso-select", "TOOL-03", "Lasso Select", "lasso", 'S', "Drag to draw a freeform selection."},
        {"move-selection", "TOOL-04", "Move Selection", "moveSelection", 'M',
         "Drag to move only the selection outline."},
        {"ellipse-select", "TOOL-05", "Ellipse Select", "ellipseSelect", 'S',
         "Click and drag to draw an elliptical selection."},
        {"zoom", "TOOL-06", "Zoom", "zoom", 'Z',
         "Left click to zoom in, right click to zoom out, drag a rectangle to zoom to that area."},
        {"magic-wand", "TOOL-07", "Magic Wand", "magicWand", 'S', "Click to select an area of similar color."},
        {"pan", "TOOL-08", "Pan", "pan", 'H',
         "Drag to pan the view. Also available by holding the space bar."},
        {"paint-bucket", "TOOL-09", "Paint Bucket", "bucket", 'F', "Click to fill an area with the primary color."},
        {"gradient", "TOOL-10", "Gradient", "gradient", 'G', "Drag to draw a gradient."},
        {"paintbrush", "TOOL-11", "Paintbrush", "paintbrush", 'B',
         "Left click to draw with the primary color, right click to draw with the secondary color."},
        {"eraser", "TOOL-12", "Eraser", "eraser", 'E', "Drag to make pixels transparent."},
        {"pencil", "TOOL-13", "Pencil", "pencil", 'P', "Draws single pixels without antialiasing."},
        {"color-picker", "TOOL-14", "Color Picker", "colorPicker", 'K',
         "Left click to set the primary color, right click to set the secondary color."},
        {"clone-stamp", "TOOL-15", "Clone Stamp", "cloneStamp", 'L',
         "Ctrl+click to set the source, then paint."},
        {"recolor", "TOOL-16", "Recolor", "recolor", 'R', "Replaces the secondary color with the primary color."},
        {"text", "TOOL-17", "Text", "text", 'T', "Click and type to add text."},
        {"line-curve", "TOOL-18", "Line/Curve", "lineCurve", 'O', "Drag to draw a line."},
        {"shapes", "TOOL-19", "Shapes", "shapes", 'O', "Drag to draw the shape."},
    };
    return kCatalog;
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
    return registry;
}

} // namespace zen::tools
