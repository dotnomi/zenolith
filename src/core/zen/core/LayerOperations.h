// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <zen/core/Document.h>

#include <memory>
#include <string>
#include <vector>

namespace zen::core {

/// History entry for changes to the whole layer stack. Layers share their tiles
/// (copy-on-write), so the snapshot only costs the changed tiles.
class LayerStackHistoryItem final : public HistoryItem {
public:
    LayerStackHistoryItem(std::string name, std::string iconName, std::vector<Layer> before, int activeBefore,
                          std::vector<Layer> after, int activeAfter);

    [[nodiscard]] std::string name() const override { return m_name; }
    [[nodiscard]] std::string iconName() const override { return m_icon; }
    void undo(Document& document) override;
    void redo(Document& document) override;
    [[nodiscard]] std::size_t memoryUsage() const override;

private:
    std::string m_name;
    std::string m_icon;
    std::vector<Layer> m_before;
    std::vector<Layer> m_after;
    int m_activeBefore;
    int m_activeAfter;
};

/// "Image ▸ Flatten" (IMG-10). Creates a history entry.
/// Returns false if the image has only one layer.
bool flattenDocument(Document& document);

} // namespace zen::core
