// SPDX-License-Identifier: GPL-3.0-or-later
#include <zen/core/Document.h>
#include <zen/core/Translate.h>

#include <algorithm>
#include <stdexcept>

namespace zen::core {

const char* blendModeName(BlendMode mode) {
    switch (mode) {
    case BlendMode::Normal: return "Normal";
    case BlendMode::Multiply: return "Multiply";
    case BlendMode::Additive: return "Additive";
    case BlendMode::ColorBurn: return "Color Burn";
    case BlendMode::ColorDodge: return "Color Dodge";
    case BlendMode::Reflect: return "Reflect";
    case BlendMode::Glow: return "Glow";
    case BlendMode::Overlay: return "Overlay";
    case BlendMode::Difference: return "Difference";
    case BlendMode::Negation: return "Negation";
    case BlendMode::Lighten: return "Lighten";
    case BlendMode::Darken: return "Darken";
    case BlendMode::Screen: return "Screen";
    case BlendMode::Xor: return "Xor";
    }
    return "Normal";
}

Document::Document(Size size) : m_size(size) {
    if (size.isEmpty() || size.width > kMaxImageDimension || size.height > kMaxImageDimension) {
        throw std::invalid_argument("Invalid image size");
    }
}

std::unique_ptr<Document> Document::createBlank(Size size, ColorBgra background) {
    auto doc = std::make_unique<Document>(size);
    Layer layer{.name = tr("Background"), .surface = TiledSurface(size)};
    layer.surface.fill(background);
    doc->addLayer(std::move(layer));
    doc->history().setBase("New Image", "new");
    return doc;
}

void Document::setDpi(double x, double y) {
    m_dpiX = x > 0 ? x : 96.0;
    m_dpiY = y > 0 ? y : 96.0;
    notifyChanged({DocumentChange::Kind::Metadata, {}, -1});
}

Layer& Document::addLayer(Layer layer, int index) {
    if (layer.surface.size() != m_size) {
        throw std::invalid_argument("Layer size does not match the document");
    }
    if (index < 0 || index > layerCount()) {
        index = layerCount();
    }
    auto it = m_layers.insert(m_layers.begin() + index, std::move(layer));
    notifyChanged({DocumentChange::Kind::Layers, bounds(), index});
    return *it;
}

Layer Document::removeLayer(int index) {
    if (layerCount() <= 1) {
        throw std::logic_error("The last layer cannot be removed");
    }
    Layer removed = std::move(m_layers[static_cast<std::size_t>(index)]);
    m_layers.erase(m_layers.begin() + index);
    m_activeLayer = std::min(m_activeLayer, layerCount() - 1);
    notifyChanged({DocumentChange::Kind::Layers, bounds(), index});
    return removed;
}

void Document::replaceLayers(std::vector<Layer> layers, int activeIndex) {
    if (layers.empty()) {
        throw std::logic_error("A document needs at least one layer");
    }
    for (const Layer& layer : layers) {
        if (layer.surface.size() != m_size) {
            throw std::invalid_argument("Layer size does not match the document");
        }
    }
    m_layers = std::move(layers);
    m_activeLayer = std::clamp(activeIndex, 0, layerCount() - 1);
    notifyChanged({DocumentChange::Kind::Layers, bounds(), -1});
}

void Document::setSelection(Selection selection) {
    if (selection == m_selection) {
        return;
    }
    const Rect dirty = m_selection.bounds().united(selection.bounds());
    m_selection = std::move(selection);
    notifyChanged({DocumentChange::Kind::Selection, dirty, -1});
}

void Document::replaceContent(Size size, std::vector<Layer> layers, int activeIndex, Selection selection) {
    if (size.isEmpty() || layers.empty()) {
        throw std::invalid_argument("Invalid image size or no layers");
    }
    for (const Layer& layer : layers) {
        if (layer.surface.size() != size) {
            throw std::invalid_argument("Layer size does not match the image size");
        }
    }
    m_size = size;
    m_layers = std::move(layers);
    m_activeLayer = std::clamp(activeIndex, 0, layerCount() - 1);
    m_selection = std::move(selection);
    notifyChanged({DocumentChange::Kind::Size, bounds(), -1});
}

void Document::setActiveLayerIndex(int index) {
    m_activeLayer = std::clamp(index, 0, layerCount() - 1);
    notifyChanged({DocumentChange::Kind::LayerProperties, {}, m_activeLayer});
}

int Document::addListener(Listener listener) {
    const int id = m_nextListenerId++;
    m_listeners.emplace_back(id, std::move(listener));
    return id;
}

void Document::removeListener(int id) {
    std::erase_if(m_listeners, [id](const auto& entry) { return entry.first == id; });
}

void Document::notifyChanged(const DocumentChange& change) {
    // Copy, so listeners may unregister during the notification.
    const auto listeners = m_listeners;
    for (const auto& [id, listener] : listeners) {
        listener(change);
    }
}

} // namespace zen::core
