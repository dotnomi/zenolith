// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <zen/tools/Tool.h>

#include <memory>
#include <string_view>
#include <vector>

namespace zen::tools {

/// All tools in the order of the Tools panel (TOOL-01 … TOOL-19).
[[nodiscard]] const std::vector<ToolInfo>& toolCatalog();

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

} // namespace zen::tools
