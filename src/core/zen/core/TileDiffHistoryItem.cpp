// SPDX-License-Identifier: GPL-3.0-or-later
#include <zen/core/TileDiffHistoryItem.h>

#include <zen/core/Document.h>

#include <stdexcept>

namespace zen::core {

TileDiffHistoryItem::TileDiffHistoryItem(std::string name, std::string iconName, int layerIndex,
                                         std::vector<Entry> entries)
    : m_name(std::move(name)), m_iconName(std::move(iconName)), m_layerIndex(layerIndex),
      m_entries(std::move(entries)) {}

std::unique_ptr<TileDiffHistoryItem> TileDiffHistoryItem::create(std::string name, std::string iconName,
                                                                 int layerIndex, const std::vector<TilePtr>& before,
                                                                 const TiledSurface& after) {
    if (static_cast<int>(before.size()) != after.tileCount()) {
        throw std::invalid_argument("Snapshot does not match the surface");
    }
    std::vector<Entry> entries;
    for (int i = 0; i < after.tileCount(); ++i) {
        TilePtr now = after.tileAt(i);
        if (now != before[static_cast<std::size_t>(i)]) {
            entries.push_back({i, before[static_cast<std::size_t>(i)], std::move(now)});
        }
    }
    if (entries.empty()) {
        return nullptr;
    }
    return std::unique_ptr<TileDiffHistoryItem>(
        new TileDiffHistoryItem(std::move(name), std::move(iconName), layerIndex, std::move(entries)));
}

std::size_t TileDiffHistoryItem::memoryUsage() const {
    std::size_t bytes = 0;
    for (const Entry& e : m_entries) {
        bytes += (e.before ? sizeof(TileData) : 0) + (e.after ? sizeof(TileData) : 0);
    }
    return bytes;
}

void TileDiffHistoryItem::apply(Document& document, bool useBefore) const {
    TiledSurface& surface = document.layer(m_layerIndex).surface;
    Rect dirty;
    for (const Entry& e : m_entries) {
        surface.setTileAt(e.index, useBefore ? e.before : e.after);
        dirty = dirty.united(surface.tileRect(e.index));
    }
    document.notifyPixelsChanged(m_layerIndex, dirty);
}

} // namespace zen::core
