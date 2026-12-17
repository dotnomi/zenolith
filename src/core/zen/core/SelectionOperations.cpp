// SPDX-License-Identifier: GPL-3.0-or-later
#include <zen/core/SelectionOperations.h>

#include <zen/core/Raster.h>
#include <zen/core/TileDiffHistoryItem.h>

#include <numeric>

namespace zen::core {

void CompoundHistoryItem::undo(Document& document) {
    for (auto it = m_items.rbegin(); it != m_items.rend(); ++it) {
        (*it)->undo(document);
    }
}

void CompoundHistoryItem::redo(Document& document) {
    for (auto& item : m_items) {
        item->redo(document);
    }
}

std::size_t CompoundHistoryItem::memoryUsage() const {
    return std::accumulate(m_items.begin(), m_items.end(), std::size_t{0},
                           [](std::size_t sum, const auto& item) { return sum + item->memoryUsage(); });
}

CanvasHistoryItem::State CanvasHistoryItem::capture(const Document& document) {
    return {document.size(), document.layers(), document.activeLayerIndex(), document.selection()};
}

void CanvasHistoryItem::restore(Document& document, const State& state) {
    document.replaceContent(state.size, state.layers, state.activeLayer, state.selection);
}

bool changeSelection(Document& document, Selection selection, std::string name, std::string iconName) {
    Selection before = document.selection();
    if (before == selection) {
        return false;
    }
    document.setSelection(selection);
    document.history().push(
        std::make_unique<SelectionHistoryItem>(std::move(name), std::move(iconName), std::move(before), std::move(selection)));
    return true;
}

bool selectAll(Document& document) {
    return changeSelection(document, Selection::all(document.size()), "Select All", "select-all");
}

bool deselect(Document& document) {
    if (document.selection().isEmpty()) {
        return false;
    }
    return changeSelection(document, {}, "Deselect All", "deselect");
}

bool invertSelection(Document& document) {
    if (document.selection().isEmpty()) {
        return false;
    }
    return changeSelection(document, document.selection().inverted(document.size()), "Invert Selection",
                           "select-invert");
}

namespace {

/// Applies `fn(pixels, count)` to all selected pixels of the active layer and creates
/// a history entry.
template <typename Fn>
bool modifySelectedPixels(Document& document, const std::string& name, const std::string& icon, Fn&& fn) {
    const Selection& selection = document.selection();
    if (selection.isEmpty()) {
        return false;
    }
    const int layerIndex = document.activeLayerIndex();
    TiledSurface& surface = document.layer(layerIndex).surface;
    const auto before = surface.snapshot();
    const Rect area = selection.bounds().intersected(document.bounds());
    forEachEditableSpan(selection, area, [&](int y, int x0, int x1) {
        const int ty = y / kTileSize;
        for (int x = x0; x < x1;) {
            const int tx = x / kTileSize;
            const int end = std::min(x1, (tx + 1) * kTileSize);
            fn(surface.mutableTile(tx, ty).row(y - ty * kTileSize) + (x - tx * kTileSize), end - x);
            x = end;
        }
    });
    auto item = TileDiffHistoryItem::create(name, icon, layerIndex, before, surface);
    if (!item) {
        return false;
    }
    document.notifyPixelsChanged(layerIndex, area);
    document.history().push(std::move(item));
    return true;
}

} // namespace

bool eraseSelection(Document& document, const std::string& name, const std::string& iconName) {
    return modifySelectedPixels(document, name, iconName, [](ColorBgra* p, int n) {
        std::fill(p, p + n, ColorBgra::transparent());
    });
}

bool fillSelection(Document& document, ColorBgra color) {
    return modifySelectedPixels(document, "Fill Selection", "bucket", [color](ColorBgra* p, int n) {
        std::fill(p, p + n, color);
    });
}

bool cropToSelection(Document& document) {
    const Selection& selection = document.selection();
    const Rect area = selection.bounds().intersected(document.bounds());
    if (selection.isEmpty() || area.isEmpty()) {
        return false;
    }
    CanvasHistoryItem::State before = CanvasHistoryItem::capture(document);
    const bool rectangular = selection.isRectangle();
    std::vector<ColorBgra> pixels(static_cast<std::size_t>(area.width) * static_cast<std::size_t>(area.height));
    std::vector<Layer> layers;
    for (const Layer& old : document.layers()) {
        Layer layer = old;
        layer.surface = TiledSurface(area.size());
        old.surface.readRect(area, pixels.data(), area.width);
        if (!rectangular) {
            for (int y = 0; y < area.height; ++y) {
                for (int x = 0; x < area.width; ++x) {
                    if (!selection.contains(area.x + x, area.y + y)) {
                        pixels[static_cast<std::size_t>(y) * static_cast<std::size_t>(area.width) +
                               static_cast<std::size_t>(x)] = ColorBgra::transparent();
                    }
                }
            }
        }
        layer.surface.writeRect(Rect::fromSize(area.size()), pixels.data(), area.width);
        layers.push_back(std::move(layer));
    }
    // The selection moves along ⚠︎ check the original's behavior (keep or deselect).
    Selection moved = selection.translated(-area.x, -area.y).clipped(Rect::fromSize(area.size()));
    document.replaceContent(area.size(), std::move(layers), document.activeLayerIndex(), moved);
    document.history().push(std::make_unique<CanvasHistoryItem>("Crop to Selection", "crop", std::move(before),
                                                                CanvasHistoryItem::capture(document)));
    return true;
}

} // namespace zen::core
