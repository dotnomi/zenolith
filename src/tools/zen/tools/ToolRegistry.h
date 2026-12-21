// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <zen/tools/Tool.h>

#include <memory>
#include <string_view>
#include <vector>

namespace zen::tools {

/// All tools in the order of the Tools panel (TOOL-01 … TOOL-19), then those of plugins.
[[nodiscard]] const std::vector<ToolInfo>& toolCatalog();
/// Zenolith's own tools only.
[[nodiscard]] const std::vector<ToolInfo>& builtinToolCatalog();
/// Tools of plugins, shown after the built-in ones; empty removes them again.
void setExtraTools(std::vector<ToolInfo> extra);

/// Registered (implemented) tools. Extension point of the future plugin API.
class ToolRegistry {
public:
    void add(std::unique_ptr<Tool> tool);
    [[nodiscard]] Tool* byId(std::string_view id) const;
    [[nodiscard]] const std::vector<std::unique_ptr<Tool>>& all() const { return m_tools; }

    /// Next tool for a key; pressing repeatedly cycles through the group
    /// (e.g. S: Rectangle → Lasso → Ellipse → Magic Wand). Implemented tools only.
    [[nodiscard]] Tool* nextForKey(char key, const Tool* current) const;

    [[nodiscard]] static ToolRegistry createDefault();

private:
    std::vector<std::unique_ptr<Tool>> m_tools;
};

std::unique_ptr<Tool> createZoomTool();
std::unique_ptr<Tool> createPanTool();
std::unique_ptr<Tool> createRectangleSelectTool();
std::unique_ptr<Tool> createEllipseSelectTool();
std::unique_ptr<Tool> createLassoSelectTool();
std::unique_ptr<Tool> createMagicWandTool();
std::unique_ptr<Tool> createMoveSelectionTool();
std::unique_ptr<Tool> createMovePixelsTool();
std::unique_ptr<Tool> createPaintBucketTool();
std::unique_ptr<Tool> createGradientTool();
std::unique_ptr<Tool> createLineCurveTool();
std::unique_ptr<Tool> createShapesTool();
std::unique_ptr<Tool> createTextTool();
std::unique_ptr<Tool> createCloneStampTool();
std::unique_ptr<Tool> createRecolorTool();
std::unique_ptr<Tool> createPaintbrushTool();
std::unique_ptr<Tool> createEraserTool();
std::unique_ptr<Tool> createPencilTool();
std::unique_ptr<Tool> createColorPickerTool();

/// Catalog entry for a tool ID (for info() implementations).
[[nodiscard]] const ToolInfo& catalogInfo(std::string_view id);

} // namespace zen::tools
