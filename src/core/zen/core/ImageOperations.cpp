// SPDX-License-Identifier: GPL-3.0-or-later
#include <zen/core/ImageOperations.h>

#include <zen/core/Compositor.h>
#include <zen/core/LayerOperations.h>
#include <zen/core/SelectionOperations.h>
#include <zen/core/Translate.h>

#include <algorithm>
#include <functional>
#include <set>

namespace zen::core {

namespace {

/// Like transformAll, but directly on the tiled surfaces (flip, rotate in 90° steps).
void remapAll(Document& document, Size newSize, Remap op, const Selection& newSelection, std::string name,
              std::string icon) {
    CanvasHistoryItem::State before = CanvasHistoryItem::capture(document);
    std::vector<Layer> layers;
    layers.reserve(std::size_t(document.layerCount()));
    for (int i = 0; i < document.layerCount(); ++i) {
        const Layer& old = document.layer(i);
        Layer layer;
        layer.name = old.name;
        layer.visible = old.visible;
        layer.blendMode = old.blendMode;
        layer.opacity = old.opacity;
        layer.surface = remapSurface(old.surface, op);
        layers.push_back(std::move(layer));
    }
    document.replaceContent(newSize, std::move(layers), document.activeLayerIndex(), newSelection);
    CanvasHistoryItem::State after = CanvasHistoryItem::capture(document);
    document.history().push(
        std::make_unique<CanvasHistoryItem>(std::move(name), std::move(icon), std::move(before), std::move(after)));
}

/// Applies `fn` to every layer and creates an image history entry.
void transformAll(Document& document, Size newSize, const std::function<ImageBuffer(const ImageBuffer&, int)>& fn,
                  const Selection& newSelection, std::string name, std::string icon) {
    CanvasHistoryItem::State before = CanvasHistoryItem::capture(document);
    std::vector<Layer> layers;
    layers.reserve(std::size_t(document.layerCount()));
    for (int i = 0; i < document.layerCount(); ++i) {
        const Layer& old = document.layer(i);
        Layer layer;
        layer.name = old.name;
        layer.visible = old.visible;
        layer.blendMode = old.blendMode;
        layer.opacity = old.opacity;
        layer.surface = surfaceFrom(fn(readSurface(old.surface), i));
        layers.push_back(std::move(layer));
    }
    document.replaceContent(newSize, std::move(layers), document.activeLayerIndex(), newSelection);
    CanvasHistoryItem::State after = CanvasHistoryItem::capture(document);
    document.history().push(
        std::make_unique<CanvasHistoryItem>(std::move(name), std::move(icon), std::move(before), std::move(after)));
}

/// New surface, old image at `offset` (canvas size, crop).
ImageBuffer placed(const ImageBuffer& src, Size size, Point offset, std::optional<ColorBgra> fill) {
    ImageBuffer out(size, fill.value_or(ColorBgra::transparent()));
    const Rect target = Rect{offset.x, offset.y, src.width(), src.height()}.intersected(Rect::fromSize(size));
    for (int y = target.top(); y < target.bottom(); ++y) {
        const ColorBgra* in = src.row(y - offset.y) + (target.x - offset.x);
        std::copy(in, in + target.width, out.row(y) + target.x);
    }
    return out;
}

void pushLayers(Document& document, std::string name, std::string icon, std::vector<Layer> after, int activeAfter) {
    std::vector<Layer> before = document.layers();
    const int activeBefore = document.activeLayerIndex();
    document.replaceLayers(after, activeAfter);
    document.history().push(std::make_unique<LayerStackHistoryItem>(std::move(name), std::move(icon), std::move(before),
                                                                    activeBefore, std::move(after), activeAfter));
}

Layer copyProperties(const Layer& from, TiledSurface surface) {
    Layer layer;
    layer.name = from.name;
    layer.visible = from.visible;
    layer.blendMode = from.blendMode;
    layer.opacity = from.opacity;
    layer.surface = std::move(surface);
    return layer;
}

} // namespace

// --- Image ------------------------------------------------------------------------------------

bool flipImage(Document& document, FlipDirection direction) {
    const Size s = document.size();
    const Affine t = direction == FlipDirection::Horizontal ? Affine{-1, 0, 0, 1, double(s.width), 0}
                                                            : Affine{1, 0, 0, -1, 0, double(s.height)};
    const Selection sel = transformSelection(document.selection(), t, Rect::fromSize(s));
    remapAll(document, s, direction == FlipDirection::Horizontal ? Remap::FlipHorizontal : Remap::FlipVertical, sel,
             direction == FlipDirection::Horizontal ? "Flip Horizontal" : "Flip Vertical",
             direction == FlipDirection::Horizontal ? "flipH" : "flipV");
    return true;
}

bool rotateImage(Document& document, int quarterTurnsClockwise) {
    const int turns = ((quarterTurnsClockwise % 4) + 4) % 4;
    if (turns == 0) {
        return false;
    }
    const Size s = document.size();
    const double w = s.width;
    const double h = s.height;
    Affine t;
    const char* name = "";
    const char* icon = "";
    switch (turns) {
    case 1: t = {0, 1, -1, 0, h, 0}; name = "Rotate 90° Clockwise"; icon = "rotateCW"; break;
    case 2: t = {-1, 0, 0, -1, w, h}; name = "Rotate 180°"; icon = "rotate180"; break;
    default: t = {0, -1, 1, 0, 0, w}; name = "Rotate 90° Counter-clockwise"; icon = "rotateCCW"; break;
    }
    const Size newSize = turns % 2 ? Size{s.height, s.width} : s;
    const Selection sel = transformSelection(document.selection(), t, Rect::fromSize(newSize));
    remapAll(document, newSize, turns == 1 ? Remap::Rotate90 : turns == 2 ? Remap::Rotate180 : Remap::Rotate270, sel,
             name, icon);
    return true;
}

bool resizeImage(Document& document, Size size, ResamplingMode mode, bool gammaCorrect, double dpiX, double dpiY) {
    if (size.isEmpty() || size.width > kMaxImageDimension || size.height > kMaxImageDimension) {
        return false;
    }
    if (size == document.size() && dpiX == document.dpiX() && dpiY == document.dpiY()) {
        return false;
    }
    const Size old = document.size();
    const Affine t = Affine::scaling(double(size.width) / old.width, double(size.height) / old.height);
    const Selection sel = transformSelection(document.selection(), t, Rect::fromSize(size));
    transformAll(
        document, size, [&](const ImageBuffer& b, int) { return resample(b, size, mode, gammaCorrect); }, sel,
        "Resize", "resize");
    document.setDpi(dpiX, dpiY); // ⚠︎ resolution is not (yet) part of the history
    return true;
}

const char* anchorName(Anchor anchor) {
    switch (anchor) {
    case Anchor::TopLeft: return "Top Left";
    case Anchor::Top: return "Top";
    case Anchor::TopRight: return "Top Right";
    case Anchor::Left: return "Left";
    case Anchor::Center: return "Middle";
    case Anchor::Right: return "Right";
    case Anchor::BottomLeft: return "Bottom Left";
    case Anchor::Bottom: return "Bottom";
    case Anchor::BottomRight: return "Bottom Right";
    }
    return "Middle";
}

Point anchorOffset(Size oldSize, Size newSize, Anchor anchor) {
    const int col = int(anchor) % 3;
    const int row = int(anchor) / 3;
    const int dx = newSize.width - oldSize.width;
    const int dy = newSize.height - oldSize.height;
    // With an odd difference the extra pixel goes to the right or bottom ⚠︎
    return {col == 0 ? 0 : (col == 1 ? dx / 2 : dx), row == 0 ? 0 : (row == 1 ? dy / 2 : dy)};
}

bool resizeCanvas(Document& document, Size size, Anchor anchor, std::optional<ColorBgra> fill) {
    if (size.isEmpty() || size.width > kMaxImageDimension || size.height > kMaxImageDimension ||
        size == document.size()) {
        return false;
    }
    const Point offset = anchorOffset(document.size(), size, anchor);
    const Selection sel = document.selection().translated(offset.x, offset.y).clipped(Rect::fromSize(size));
    transformAll(
        document, size,
        [&](const ImageBuffer& b, int index) { return placed(b, size, offset, index == 0 ? fill : std::nullopt); },
        sel, "Canvas Size", "canvasSize");
    return true;
}

bool autoCrop(Document& document) {
    const std::vector<ColorBgra> flat = flatten(document);
    const Size s = document.size();
    const ColorBgra border = flat.front();
    int minX = s.width;
    int minY = s.height;
    int maxX = -1;
    int maxY = -1;
    for (int y = 0; y < s.height; ++y) {
        const ColorBgra* row = flat.data() + std::size_t(y) * std::size_t(s.width);
        for (int x = 0; x < s.width; ++x) {
            const ColorBgra c = row[x];
            // Fully transparent pixels count as equal regardless of their color.
            const bool same = c == border || (c.a == 0 && border.a == 0);
            if (!same) {
                minX = std::min(minX, x);
                maxX = std::max(maxX, x);
                minY = std::min(minY, y);
                maxY = std::max(maxY, y);
            }
        }
    }
    if (maxX < 0) {
        return false;
    }
    const Rect content{minX, minY, maxX - minX + 1, maxY - minY + 1};
    if (content == document.bounds()) {
        return false;
    }
    const Selection sel = document.selection().translated(-content.x, -content.y).clipped(Rect::fromSize(content.size()));
    transformAll(
        document, content.size(),
        [&](const ImageBuffer& b, int) { return placed(b, content.size(), {-content.x, -content.y}, std::nullopt); }, sel,
        "Auto Crop", "autoCrop");
    return true;
}

// --- Layers -----------------------------------------------------------------------------------

std::string nextLayerName(const Document& document) {
    // Translatable pattern "Layer %1" (German "Ebene %1")
    const std::string pattern = tr("Layer %1");
    const std::size_t at = pattern.find("%1");
    const std::string prefix = at == std::string::npos ? pattern + " " : pattern.substr(0, at);
    const std::string suffix = at == std::string::npos ? std::string() : pattern.substr(at + 2);
    std::set<int> used;
    for (const Layer& layer : document.layers()) {
        const std::string& name = layer.name;
        if (name.size() > prefix.size() + suffix.size() && name.rfind(prefix, 0) == 0 &&
            name.compare(name.size() - suffix.size(), suffix.size(), suffix) == 0) {
            const std::string digits = name.substr(prefix.size(), name.size() - prefix.size() - suffix.size());
            try {
                std::size_t pos = 0;
                const int n = std::stoi(digits, &pos);
                if (pos == digits.size()) {
                    used.insert(n);
                }
            } catch (...) {
            }
        }
    }
    int n = 2;
    while (used.contains(n)) {
        ++n;
    }
    return prefix + std::to_string(n) + suffix;
}

bool addNewLayer(Document& document) {
    std::vector<Layer> layers = document.layers();
    Layer layer;
    layer.name = nextLayerName(document);
    layer.surface = TiledSurface(document.size());
    const int index = document.activeLayerIndex() + 1;
    layers.insert(layers.begin() + index, std::move(layer));
    pushLayers(document, "Add New Layer", "layerAdd", std::move(layers), index);
    return true;
}

bool deleteLayer(Document& document) {
    if (document.layerCount() <= 1) {
        return false;
    }
    std::vector<Layer> layers = document.layers();
    const int index = document.activeLayerIndex();
    layers.erase(layers.begin() + index);
    pushLayers(document, "Delete Layer", "delete", std::move(layers), std::max(0, index - 1));
    return true;
}

bool duplicateLayer(Document& document) {
    std::vector<Layer> layers = document.layers();
    const int index = document.activeLayerIndex();
    Layer copy = layers[std::size_t(index)]; // tiles are shared (copy-on-write)
    std::string name = tr("%1 copy"); // ⚠︎ check the naming scheme against the original
    if (const auto at = name.find("%1"); at != std::string::npos) {
        name.replace(at, 2, copy.name);
    }
    copy.name = name;
    layers.insert(layers.begin() + index + 1, std::move(copy));
    pushLayers(document, "Duplicate Layer", "copy", std::move(layers), index + 1);
    return true;
}

bool mergeLayerDown(Document& document) {
    const int index = document.activeLayerIndex();
    if (index <= 0) {
        return false;
    }
    std::vector<Layer> layers = document.layers();
    const Layer& upper = layers[std::size_t(index)];
    Layer& lower = layers[std::size_t(index - 1)];
    if (upper.visible && upper.opacity > 0) {
        ImageBuffer below = readSurface(lower.surface);
        const ImageBuffer above = readSurface(upper.surface);
        for (int y = 0; y < below.height(); ++y) {
            blendLayer(upper.blendMode, below.row(y), above.row(y), below.width(), upper.opacity);
        }
        lower.surface = surfaceFrom(below);
    }
    layers.erase(layers.begin() + index);
    pushLayers(document, "Merge Layer Down", "merge", std::move(layers), index - 1);
    return true;
}

bool moveLayer(Document& document, int delta) {
    const int index = document.activeLayerIndex();
    const int target = index + delta;
    if (delta == 0 || target < 0 || target >= document.layerCount()) {
        return false;
    }
    std::vector<Layer> layers = document.layers();
    std::swap(layers[std::size_t(index)], layers[std::size_t(target)]);
    pushLayers(document, delta > 0 ? "Move Layer Up" : "Move Layer Down",
               delta > 0 ? "arrowUp" : "arrowDown", std::move(layers), target);
    return true;
}

bool flipLayer(Document& document, FlipDirection direction) {
    std::vector<Layer> layers = document.layers();
    const int index = document.activeLayerIndex();
    Layer& layer = layers[std::size_t(index)];
    layer = copyProperties(layer, remapSurface(layer.surface, direction == FlipDirection::Horizontal
                                                                  ? Remap::FlipHorizontal
                                                                  : Remap::FlipVertical));
    pushLayers(document, direction == FlipDirection::Horizontal ? "Flip Layer Horizontal" : "Flip Layer Vertical",
               direction == FlipDirection::Horizontal ? "flipH" : "flipV", std::move(layers), index);
    return true;
}

LayerProperties layerProperties(const Layer& layer) {
    return {layer.name, layer.visible, layer.blendMode, layer.opacity};
}

void applyLayerProperties(Document& document, int index, const LayerProperties& properties) {
    Layer& layer = document.layer(index);
    layer.name = properties.name;
    layer.visible = properties.visible;
    layer.blendMode = properties.blendMode;
    layer.opacity = properties.opacity;
    document.notifyChanged({DocumentChange::Kind::LayerProperties, document.bounds(), index});
}

bool setLayerProperties(Document& document, int index, const LayerProperties& properties, std::string historyName) {
    if (index < 0 || index >= document.layerCount() || layerProperties(document.layer(index)) == properties) {
        return false;
    }
    std::vector<Layer> layers = document.layers();
    Layer& layer = layers[std::size_t(index)];
    layer.name = properties.name;
    layer.visible = properties.visible;
    layer.blendMode = properties.blendMode;
    layer.opacity = properties.opacity;
    pushLayers(document, std::move(historyName), "properties", std::move(layers), document.activeLayerIndex());
    return true;
}

int commitLayerProperties(Document& document, int index, const LayerProperties& properties) {
    if (index < 0 || index >= document.layerCount()) {
        return 0;
    }
    // Order as the fields in the dialog ⚠︎ visibility last (not observed together with others)
    int steps = 0;
    LayerProperties p = layerProperties(document.layer(index));
    auto step = [&](auto LayerProperties::*field, const char* name) {
        if (p.*field == properties.*field) {
            return;
        }
        p.*field = properties.*field;
        std::vector<Layer> layers = document.layers();
        Layer& layer = layers[std::size_t(index)];
        layer.name = p.name;
        layer.visible = p.visible;
        layer.blendMode = p.blendMode;
        layer.opacity = p.opacity;
        pushLayers(document, name, "properties", std::move(layers), document.activeLayerIndex());
        ++steps;
    };
    step(&LayerProperties::name, "Layer Name");
    step(&LayerProperties::opacity, "Layer Opacity");
    step(&LayerProperties::blendMode, "Layer Blend Mode");
    step(&LayerProperties::visible, "Layer Visibility");
    return steps;
}

bool addImageAsLayer(Document& document, const ImageBuffer& image, std::string name, Point position, bool growCanvas,
                     std::string historyName, std::string iconName) {
    if (image.size.isEmpty()) {
        return false;
    }
    Size size = document.size();
    if (growCanvas) {
        size = {std::min(kMaxImageDimension, std::max(size.width, position.x + image.width())),
                std::min(kMaxImageDimension, std::max(size.height, position.y + image.height()))};
    }
    Layer layer;
    layer.name = std::move(name);
    layer.surface = surfaceFrom(placed(image, size, position, std::nullopt));
    const int index = document.activeLayerIndex() + 1;
    if (size == document.size()) {
        std::vector<Layer> layers = document.layers();
        layers.insert(layers.begin() + index, std::move(layer));
        pushLayers(document, std::move(historyName), std::move(iconName), std::move(layers), index);
        return true;
    }
    // Canvas grows: extend all layers (anchored top left), then insert the new one.
    CanvasHistoryItem::State before = CanvasHistoryItem::capture(document);
    std::vector<Layer> layers;
    for (const Layer& old : document.layers()) {
        layers.push_back(copyProperties(old, surfaceFrom(placed(readSurface(old.surface), size, {0, 0}, std::nullopt))));
    }
    layers.insert(layers.begin() + index, std::move(layer));
    document.replaceContent(size, std::move(layers), index, document.selection());
    CanvasHistoryItem::State after = CanvasHistoryItem::capture(document);
    document.history().push(std::make_unique<CanvasHistoryItem>(std::move(historyName), std::move(iconName),
                                                                std::move(before), std::move(after)));
    return true;
}

} // namespace zen::core
