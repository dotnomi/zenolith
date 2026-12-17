// SPDX-License-Identifier: GPL-3.0-or-later
// PNG via the simplified libpng API (without setjmp). The resolution (pHYs) is read and
// written by hand because the simplified API does not cover it.
#include <zen/core/Compositor.h>
#include <zen/io/FileTypeRegistry.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <new>

#include <png.h>
#include <zlib.h>

namespace zen::io {

namespace {

constexpr std::array<std::uint8_t, 8> kSignature{0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
constexpr double kInchesPerMeter = 0.0254;

std::uint32_t readBE32(const std::uint8_t* p) {
    return (std::uint32_t{p[0]} << 24) | (std::uint32_t{p[1]} << 16) | (std::uint32_t{p[2]} << 8) | p[3];
}

void writeBE32(Bytes& out, std::uint32_t v) {
    out.push_back(static_cast<std::uint8_t>(v >> 24));
    out.push_back(static_cast<std::uint8_t>(v >> 16));
    out.push_back(static_cast<std::uint8_t>(v >> 8));
    out.push_back(static_cast<std::uint8_t>(v));
}

/// Looks for the pHYs chunk before the image data. Returns pixels per meter or 0.
std::pair<double, double> readDpi(ByteSpan data) {
    std::size_t pos = kSignature.size();
    while (pos + 12 <= data.size()) {
        const std::uint32_t len = readBE32(data.data() + pos);
        const std::uint8_t* type = data.data() + pos + 4;
        if (len > data.size() - pos - 12) {
            break;
        }
        if (std::memcmp(type, "IDAT", 4) == 0 || std::memcmp(type, "IEND", 4) == 0) {
            break;
        }
        if (std::memcmp(type, "pHYs", 4) == 0 && len == 9) {
            const std::uint8_t* p = type + 4;
            if (p[8] == 1) { // unit: meter
                return {readBE32(p) * kInchesPerMeter, readBE32(p + 4) * kInchesPerMeter};
            }
            break;
        }
        pos += 12 + len;
    }
    return {0.0, 0.0};
}

/// Inserts a pHYs chunk after IHDR.
Bytes insertDpi(const Bytes& png, double dpiX, double dpiY) {
    constexpr std::size_t kAfterIhdr = 8 + 8 + 13 + 4;
    if (png.size() < kAfterIhdr) {
        return png;
    }
    Bytes chunk;
    writeBE32(chunk, 9);
    const char type[] = {'p', 'H', 'Y', 's'};
    chunk.insert(chunk.end(), type, type + 4);
    writeBE32(chunk, static_cast<std::uint32_t>(std::lround(dpiX / kInchesPerMeter)));
    writeBE32(chunk, static_cast<std::uint32_t>(std::lround(dpiY / kInchesPerMeter)));
    chunk.push_back(1);
    const uLong crc = crc32(0L, chunk.data() + 4, 4 + 9);
    writeBE32(chunk, static_cast<std::uint32_t>(crc));

    Bytes out;
    out.reserve(png.size() + chunk.size());
    out.insert(out.end(), png.begin(), png.begin() + kAfterIhdr);
    out.insert(out.end(), chunk.begin(), chunk.end());
    out.insert(out.end(), png.begin() + kAfterIhdr, png.end());
    return out;
}

struct PngImage {
    png_image image{};
    PngImage() {
        std::memset(&image, 0, sizeof image);
        image.version = PNG_IMAGE_VERSION;
    }
    ~PngImage() { png_image_free(&image); }
    PngImage(const PngImage&) = delete;
    PngImage& operator=(const PngImage&) = delete;
};

class PngFileType final : public FileType {
public:
    FileTypeInfo info() const override { return {"png", "PNG", {"png"}, {"image/png"}, false, true}; }

    bool matchesSignature(ByteSpan head) const override {
        return head.size() >= kSignature.size() && std::equal(kSignature.begin(), kSignature.end(), head.begin());
    }

    std::unique_ptr<core::Document> load(ByteSpan data) const override {
        PngImage png;
        if (!png_image_begin_read_from_memory(&png.image, data.data(), data.size())) {
            throw FormatError(std::string("The PNG file is damaged (") + png.image.message + ").");
        }
        checkImageSize(png.image.width, png.image.height);
        png.image.format = PNG_FORMAT_BGRA;
        const core::Size size{static_cast<int>(png.image.width), static_cast<int>(png.image.height)};
        std::vector<core::ColorBgra> pixels;
        try {
            pixels.resize(static_cast<std::size_t>(size.width) * static_cast<std::size_t>(size.height));
        } catch (const std::bad_alloc&) {
            throw FormatError("Not enough memory for this image.");
        }
        if (!png_image_finish_read(&png.image, nullptr, pixels.data(), static_cast<png_int_32>(size.width * 4),
                                   nullptr)) {
            throw FormatError(std::string("The PNG file is damaged (") + png.image.message + ").");
        }
        const auto [dpiX, dpiY] = readDpi(data);
        return documentFromPixels(size, pixels.data(), dpiX, dpiY);
    }

    Bytes save(const core::Document& document, const PropertyValues& /*options*/) const override {
        const std::vector<core::ColorBgra> pixels = core::flatten(document);
        const core::Size size = document.size();
        const bool opaque = std::ranges::all_of(pixels, [](const core::ColorBgra& c) { return c.a == 255; });

        // "Automatic": opaque images as 24 bit, otherwise 32 bit (like the bit depth option "Auto").
        std::vector<std::uint8_t> bgr;
        const void* buffer = pixels.data();
        png_int_32 stride = size.width * 4;
        PngImage png;
        png.image.width = static_cast<png_uint_32>(size.width);
        png.image.height = static_cast<png_uint_32>(size.height);
        png.image.format = PNG_FORMAT_BGRA;
        if (opaque) {
            bgr.resize(pixels.size() * 3);
            for (std::size_t i = 0; i < pixels.size(); ++i) {
                bgr[i * 3] = pixels[i].b;
                bgr[i * 3 + 1] = pixels[i].g;
                bgr[i * 3 + 2] = pixels[i].r;
            }
            buffer = bgr.data();
            stride = size.width * 3;
            png.image.format = PNG_FORMAT_BGR;
        }

        png_alloc_size_t bytes = 0;
        if (!png_image_write_to_memory(&png.image, nullptr, &bytes, 0, buffer, stride, nullptr)) {
            throw FormatError(std::string("PNG could not be created (") + png.image.message + ").");
        }
        Bytes out(bytes);
        if (!png_image_write_to_memory(&png.image, out.data(), &bytes, 0, buffer, stride, nullptr)) {
            throw FormatError(std::string("PNG could not be created (") + png.image.message + ").");
        }
        out.resize(bytes);
        return insertDpi(out, document.dpiX(), document.dpiY());
    }
};

} // namespace

std::unique_ptr<FileType> createPngFileType() { return std::make_unique<PngFileType>(); }

} // namespace zen::io
