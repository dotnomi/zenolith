// SPDX-License-Identifier: GPL-3.0-or-later
#include <zen/io/FileType.h>

#include <algorithm>

namespace zen::io {

int propertyValue(const PropertySchema& schema, const PropertyValues& values, const std::string& id) {
    for (const PropertyInfo& p : schema) {
        if (p.id == id) {
            const auto it = values.find(id);
            return it == values.end() ? p.defaultValue : std::clamp(it->second, p.minimum, p.maximum);
        }
    }
    throw std::invalid_argument("Unknown property: " + id);
}

void checkImageSize(std::int64_t width, std::int64_t height) {
    if (width <= 0 || height <= 0) {
        throw FormatError("The file contains an image without area.");
    }
    if (width > core::kMaxImageDimension || height > core::kMaxImageDimension) {
        throw FormatError("The image is larger than 65,535 × 65,535 pixels.");
    }
}

std::unique_ptr<core::Document> documentFromPixels(core::Size size, const core::ColorBgra* pixels, double dpiX,
                                                   double dpiY) {
    auto doc = std::make_unique<core::Document>(size);
    core::Layer layer{.name = "Background", .surface = core::TiledSurface(size)};
    layer.surface.writeRect(core::Rect::fromSize(size), pixels, size.width);
    doc->addLayer(std::move(layer));
    doc->setDpi(dpiX, dpiY);
    doc->history().setBase("Open", "open");
    return doc;
}

} // namespace zen::io
