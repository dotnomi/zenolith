// SPDX-License-Identifier: GPL-3.0-or-later
#include <zen/core/Compositor.h>
#include <zen/core/Resample.h>
#include <zen/io/FileAccess.h>
#include <zen/io/FileTypeRegistry.h>
#include <zen/io/Thumbnail.h>

#include <algorithm>
#include <cmath>

namespace zen::io {

Bytes renderThumbnail(const FileTypeRegistry& registry, const std::filesystem::path& path, int maxSize) {
    const Bytes bytes = readFile(path);
    const FileType* type = registry.detect(bytes, path);
    if (!type) {
        throw FormatError("The file format is not supported.");
    }
    const auto document = type->load(bytes);
    core::ImageBuffer image(document->size());
    image.pixels = core::flatten(*document);
    maxSize = std::max(1, maxSize);
    const int longest = std::max(image.width(), image.height());
    if (longest > maxSize) {
        const double scale = double(maxSize) / double(longest);
        const core::Size size{std::max(1, int(std::lround(image.width() * scale))),
                              std::max(1, int(std::lround(image.height() * scale)))};
        image = core::resample(image, size, core::ResamplingMode::Bicubic, false);
    }
    const FileType* png = registry.byId("png");
    // 32-bit PNG (bit depth choice 1)
    return png->save(*documentFromPixels(image.size, image.pixels.data(), 96, 96), {{"bitDepth", 1}});
}

} // namespace zen::io
