// SPDX-License-Identifier: GPL-3.0-or-later
#include <zen/io/FileType.h>

#include <zen/core/Translate.h>

#include <cstring>

#include <zlib.h>

namespace zen::io {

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
    core::Layer layer{.name = core::tr("Background"), .surface = core::TiledSurface(size)};
    layer.surface.writeRect(core::Rect::fromSize(size), pixels, size.width);
    doc->addLayer(std::move(layer));
    doc->setDpi(dpiX, dpiY);
    doc->history().setBase("Open", "open");
    return doc;
}

void applyExifOrientation(std::vector<core::ColorBgra>& pixels, core::Size& size, int orientation) {
    if (orientation < 2 || orientation > 8) {
        return;
    }
    const int w = size.width;
    const int h = size.height;
    const bool swap = orientation >= 5;
    const core::Size out = swap ? core::Size{h, w} : size;
    std::vector<core::ColorBgra> result(pixels.size());
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            int nx = x;
            int ny = y;
            switch (orientation) {
            case 2: nx = w - 1 - x; break;                     // mirrored horizontally
            case 3: nx = w - 1 - x; ny = h - 1 - y; break;     // 180°
            case 4: ny = h - 1 - y; break;                     // mirrored vertically
            case 5: nx = y; ny = x; break;                     // transposed
            case 6: nx = h - 1 - y; ny = x; break;             // 90° clockwise
            case 7: nx = h - 1 - y; ny = w - 1 - x; break;     // transverse
            case 8: nx = y; ny = w - 1 - x; break;             // 90° counterclockwise
            default: break;
            }
            result[std::size_t(ny) * std::size_t(out.width) + std::size_t(nx)] =
                pixels[std::size_t(y) * std::size_t(w) + std::size_t(x)];
        }
    }
    pixels = std::move(result);
    size = out;
}

std::unique_ptr<core::Document> documentFromPixels(core::Size size, std::vector<core::ColorBgra> pixels, double dpiX,
                                                   double dpiY, core::ImageMetadata metadata) {
    // The pixels are always RGB; grayscale/CMYK profiles no longer match them.
    const auto& icc = metadata.iccProfile;
    if (icc.size() < 132 || std::memcmp(icc.data() + 16, "RGB ", 4) != 0 || std::memcmp(icc.data() + 36, "acsp", 4) != 0) {
        metadata.iccProfile.clear();
    }
    const int orientation = core::exifOrientation(metadata.exif);
    if (orientation > 1) {
        applyExifOrientation(pixels, size, orientation);
        core::resetExifOrientation(metadata.exif);
        if (orientation >= 5) {
            std::swap(dpiX, dpiY);
        }
    }
    auto doc = documentFromPixels(size, pixels.data(), dpiX, dpiY);
    doc->setMetadata(std::move(metadata));
    return doc;
}

Bytes inflateZlib(ByteSpan data, std::size_t limit) {
    z_stream z{};
    if (inflateInit(&z) != Z_OK) {
        throw FormatError("zlib not available.");
    }
    Bytes out;
    std::uint8_t buffer[16384];
    z.next_in = const_cast<Bytef*>(data.data());
    z.avail_in = uInt(data.size());
    int rc = Z_OK;
    while (rc != Z_STREAM_END) {
        z.next_out = buffer;
        z.avail_out = sizeof buffer;
        rc = inflate(&z, Z_NO_FLUSH);
        if (rc != Z_OK && rc != Z_STREAM_END) {
            inflateEnd(&z);
            throw FormatError("Compressed metadata is damaged.");
        }
        out.insert(out.end(), buffer, buffer + (sizeof buffer - z.avail_out));
        if (out.size() > limit || (rc == Z_OK && z.avail_in == 0 && z.avail_out != 0)) {
            inflateEnd(&z);
            throw FormatError("Compressed metadata is damaged.");
        }
    }
    inflateEnd(&z);
    return out;
}

Bytes deflateZlib(ByteSpan data) {
    uLongf size = compressBound(uLong(data.size()));
    Bytes out(size);
    if (compress2(out.data(), &size, data.data(), uLong(data.size()), Z_BEST_COMPRESSION) != Z_OK) {
        throw FormatError("Metadata could not be compressed.");
    }
    out.resize(size);
    return out;
}

} // namespace zen::io
