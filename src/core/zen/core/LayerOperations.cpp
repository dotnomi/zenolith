// SPDX-License-Identifier: GPL-3.0-or-later
#include <zen/core/LayerOperations.h>

#include <zen/core/Compositor.h>

namespace zen::core {

LayerStackHistoryItem::LayerStackHistoryItem(std::string name, std::string iconName, std::vector<Layer> before,
                                             int activeBefore, std::vector<Layer> after, int activeAfter)
    : m_name(std::move(name)), m_icon(std::move(iconName)), m_before(std::move(before)), m_after(std::move(after)),
      m_activeBefore(activeBefore), m_activeAfter(activeAfter) {}

void LayerStackHistoryItem::undo(Document& document) { document.replaceLayers(m_before, m_activeBefore); }

void LayerStackHistoryItem::redo(Document& document) { document.replaceLayers(m_after, m_activeAfter); }

std::size_t LayerStackHistoryItem::memoryUsage() const {
    // Rough upper bound: allocated tiles of both states (shared tiles counted twice).
    std::size_t bytes = 0;
    for (const auto* layers : {&m_before, &m_after}) {
        for (const Layer& layer : *layers) {
            for (const auto& tile : layer.surface.snapshot()) {
                bytes += tile ? sizeof(TileData) : 0;
            }
        }
    }
    return bytes;
}

bool flattenDocument(Document& document) {
    if (document.layerCount() <= 1) {
        return false;
    }
    std::vector<Layer> before = document.layers();
    const int activeBefore = document.activeLayerIndex();

    Layer flat;
    flat.name = document.layer(0).name;
    flat.surface = TiledSurface(document.size());
    const std::vector<ColorBgra> pixels = flatten(document);
    flat.surface.writeRect(document.bounds(), pixels.data(), document.size().width);

    std::vector<Layer> after;
    after.push_back(std::move(flat));
    document.replaceLayers(after, 0);
    document.history().push(std::make_unique<LayerStackHistoryItem>("Flatten", "merge",
                                                                    std::move(before), activeBefore,
                                                                    std::move(after), 0));
    return true;
}

} // namespace zen::core
