// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <zen/core/History.h>
#include <zen/core/TiledSurface.h>

#include <memory>
#include <string>
#include <vector>

namespace zen::core {

/// History entry for pixel changes of a layer.
///
/// Stores only the changed tiles (old and new reference). Thanks to copy-on-write this costs
/// hardly any extra memory. Typical use:
///
/// ```
/// auto before = layer.surface.snapshot();
/// ... change pixels ...
/// history.push(TileDiffHistoryItem::create("Paintbrush", "paintbrush", index, before, layer.surface));
/// ```
class TileDiffHistoryItem final : public HistoryItem {
public:
    /// Returns nullptr if no tile has changed.
    static std::unique_ptr<TileDiffHistoryItem> create(std::string name, std::string iconName, int layerIndex,
                                                       const std::vector<TilePtr>& before, const TiledSurface& after);

    [[nodiscard]] std::string name() const override { return m_name; }
    [[nodiscard]] std::string iconName() const override { return m_iconName; }
    void undo(Document& document) override { apply(document, true); }
    void redo(Document& document) override { apply(document, false); }
    [[nodiscard]] std::size_t memoryUsage() const override;

    [[nodiscard]] int changedTileCount() const { return static_cast<int>(m_entries.size()); }

private:
    struct Entry {
        int index = 0;
        TilePtr before;
        TilePtr after;
    };

    TileDiffHistoryItem(std::string name, std::string iconName, int layerIndex, std::vector<Entry> entries);
    void apply(Document& document, bool useBefore) const;

    std::string m_name;
    std::string m_iconName;
    int m_layerIndex = 0;
    std::vector<Entry> m_entries;
};

} // namespace zen::core
