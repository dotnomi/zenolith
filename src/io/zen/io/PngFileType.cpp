// SPDX-License-Identifier: GPL-3.0-or-later
// PNG: reading via the simplified libpng API, writing via the full API (palette,
// bit depths 1–32, interlacing). Resolution (pHYs) and metadata (iCCP, eXIf, XMP) are
// read directly from the chunks when loading.
#include <zen/core/Compositor.h>
#include <zen/io/FileTypeRegistry.h>
#include <zen/io/SaveOptions.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <csetjmp>
#include <new>
#include <string>

#include <png.h>

namespace zen::io {

namespace {

constexpr std::array<std::uint8_t, 8> kSignature{0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
constexpr double kInchesPerMeter = 0.0254;

std::uint32_t readBE32(const std::uint8_t* p) {
    return (std::uint32_t{p[0]} << 24) | (std::uint32_t{p[1]} << 16) | (std::uint32_t{p[2]} << 8) | p[3];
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

/// Reads color profile (iCCP), EXIF (eXIf) and XMP (iTXt "XML:com.adobe.xmp") from the chunks.
/// Damaged metadata is skipped; the image itself stays readable.
core::ImageMetadata readMetadata(ByteSpan data) {
    core::ImageMetadata meta;
    std::size_t pos = kSignature.size();
    while (pos + 12 <= data.size()) {
        const std::uint32_t len = readBE32(data.data() + pos);
        if (len > data.size() - pos - 12) {
            break;
        }
        const std::uint8_t* type = data.data() + pos + 4;
        const std::uint8_t* body = type + 4;
        const ByteSpan chunk(body, len);
        if (std::memcmp(type, "IEND", 4) == 0) {
            break;
        }
        try {
            if (std::memcmp(type, "iCCP", 4) == 0 && meta.iccProfile.empty()) {
                const auto* nul = static_cast<const std::uint8_t*>(std::memchr(body, 0, std::min<std::size_t>(len, 80)));
                if (nul != nullptr && std::size_t(nul - body) + 2 <= len && nul[1] == 0) {
                    meta.iccProfile = inflateZlib(chunk.subspan(std::size_t(nul - body) + 2), 16u << 20);
                }
            } else if (std::memcmp(type, "eXIf", 4) == 0 && meta.exif.empty()) {
                meta.exif.assign(chunk.begin(), chunk.end());
            } else if (std::memcmp(type, "iTXt", 4) == 0 && meta.xmp.empty()) {
                static constexpr char kKey[] = "XML:com.adobe.xmp";
                if (len > sizeof kKey + 2 && std::memcmp(body, kKey, sizeof kKey) == 0) {
                    // keyword\0, compression flag, method, language\0, translated keyword\0, text
                    std::size_t p = sizeof kKey;
                    const bool compressed = body[p] != 0;
                    p += 2;
                    for (int field = 0; field < 2 && p < len; ++field) {
                        const auto* end = static_cast<const std::uint8_t*>(std::memchr(body + p, 0, len - p));
                        p = end ? std::size_t(end - body) + 1 : len;
                    }
                    if (p <= len) {
                        const Bytes text = compressed ? inflateZlib(chunk.subspan(p)) : Bytes(body + p, body + len);
                        meta.xmp.assign(text.begin(), text.end());
                    }
                }
            }
        } catch (const FormatError&) {
            // ignore metadata
        }
        pos += 12 + len;
    }
    return meta;
}

/// Input for the writer: fully prepared rows.
struct PngData {
    int width = 0;
    int height = 0;
    int colorType = PNG_COLOR_TYPE_RGB_ALPHA;
    int bitDepth = 8;
    bool interlace = false;
    std::vector<std::uint8_t> rows; ///< height × rowBytes
    std::size_t rowBytes = 0;
    std::vector<png_color> palette;
    std::vector<png_byte> trns;
    double dpiX = 96;
    double dpiY = 96;
    const core::ImageMetadata* metadata = nullptr;
};

void writeCallback(png_structp png, png_bytep data, png_size_t length) {
    auto* out = static_cast<Bytes*>(png_get_io_ptr(png));
    try {
        out->insert(out->end(), data, data + length);
    } catch (...) {
        png_error(png, "Not enough memory");
    }
}

void flushCallback(png_structp /*png*/) {}

[[noreturn]] void errorCallback(png_structp png, png_const_charp message) {
    auto* text = static_cast<std::string*>(png_get_error_ptr(png));
    if (text != nullptr) {
        *text = message;
    }
    png_longjmp(png, 1);
}

void warningCallback(png_structp /*png*/, png_const_charp /*message*/) {}

/// Full libpng API (palette with 1–8 bits, tRNS, interlacing). No C++ objects with a
/// destructor are created between setjmp and longjmp.
bool writePng(const PngData& in, Bytes& out, std::string& error) {
    png_structp png = png_create_write_struct(PNG_LIBPNG_VER_STRING, &error, errorCallback, warningCallback);
    if (png == nullptr) {
        error = "libpng not available";
        return false;
    }
    png_infop info = png_create_info_struct(png);
    std::vector<png_bytep> rowPointers(std::size_t(in.height));
    for (int y = 0; y < in.height; ++y) {
        rowPointers[std::size_t(y)] = const_cast<png_bytep>(in.rows.data() + std::size_t(y) * in.rowBytes);
    }
    if (info == nullptr || setjmp(png_jmpbuf(png))) {
        png_destroy_write_struct(&png, &info);
        return false;
    }
    png_set_write_fn(png, &out, writeCallback, flushCallback);
    png_set_benign_errors(png, 1); // only report questionable ICC profiles, do not abort
    png_set_IHDR(png, info, png_uint_32(in.width), png_uint_32(in.height), in.bitDepth, in.colorType,
                 in.interlace ? PNG_INTERLACE_ADAM7 : PNG_INTERLACE_NONE, PNG_COMPRESSION_TYPE_DEFAULT,
                 PNG_FILTER_TYPE_DEFAULT);
    if (!in.palette.empty()) {
        png_set_PLTE(png, info, in.palette.data(), int(in.palette.size()));
    }
    if (!in.trns.empty()) {
        png_set_tRNS(png, info, in.trns.data(), int(in.trns.size()), nullptr);
    }
    png_set_pHYs(png, info, png_uint_32(std::lround(in.dpiX / kInchesPerMeter)),
                 png_uint_32(std::lround(in.dpiY / kInchesPerMeter)), PNG_RESOLUTION_METER);
    png_text xmpText{};
    if (in.metadata != nullptr) {
        const core::ImageMetadata& m = *in.metadata;
        if (!m.iccProfile.empty()) {
            png_set_iCCP(png, info, "ICC Profile", PNG_COMPRESSION_TYPE_BASE, m.iccProfile.data(),
                         png_uint_32(m.iccProfile.size()));
        }
        if (!m.exif.empty()) {
            png_set_eXIf_1(png, info, png_uint_32(m.exif.size()), const_cast<png_bytep>(m.exif.data()));
        }
        if (!m.xmp.empty()) {
            xmpText.compression = PNG_ITXT_COMPRESSION_NONE;
            xmpText.key = const_cast<png_charp>("XML:com.adobe.xmp");
            xmpText.text = const_cast<png_charp>(m.xmp.c_str());
            xmpText.itxt_length = m.xmp.size();
            png_set_text(png, info, &xmpText, 1);
        }
    }
    png_set_rows(png, info, rowPointers.data());
    png_write_png(png, info, PNG_TRANSFORM_IDENTITY, nullptr);
    png_destroy_write_struct(&png, &info);
    return true;
}

const std::vector<int> kDepths{32, 24, 8, 4, 2, 1};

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
        return documentFromPixels(size, std::move(pixels), dpiX, dpiY, readMetadata(data));
    }

    PropertySchema saveOptions() const override {
        PropertySchema s{saveopt::bitDepth(kDepths)};
        saveopt::addQuantizer(s, true, "bitDepth", saveopt::indexedEntries(kDepths));
        s.push_back(Property::flag("interlace", "Interlaced", false));
        return s;
    }

    Bytes save(const core::Document& document, const PropertyValues& options) const override {
        const PropertyValues v = resolvedOptions(options);
        std::vector<core::ColorBgra> pixels = core::flatten(document);
        const core::Size size = document.size();
        int depth = saveopt::chosenDepth(v, kDepths);
        if (depth == 0) {
            depth = core::autoBitDepth(pixels.data(), pixels.size());
        }
        PngData png;
        png.width = size.width;
        png.height = size.height;
        png.interlace = v.flag("interlace");
        png.dpiX = document.dpiX();
        png.dpiY = document.dpiY();
        png.metadata = &document.metadata();
        const std::size_t w = std::size_t(size.width);
        if (depth == 32 || depth == 24) {
            if (depth == 24) {
                saveopt::flattenOnWhite(pixels);
            }
            const std::size_t channels = depth / 8;
            png.colorType = depth == 32 ? PNG_COLOR_TYPE_RGB_ALPHA : PNG_COLOR_TYPE_RGB;
            png.rowBytes = w * channels;
            png.rows.resize(png.rowBytes * std::size_t(size.height));
            for (std::size_t i = 0; i < pixels.size(); ++i) {
                std::uint8_t* p = png.rows.data() + i * channels;
                p[0] = pixels[i].r;
                p[1] = pixels[i].g;
                p[2] = pixels[i].b;
                if (channels == 4) {
                    p[3] = pixels[i].a;
                }
            }
        } else {
            const core::IndexedImage img =
                core::quantize(pixels.data(), size.width, size.height, saveopt::quantizeOptions(v, 1 << depth, true));
            png.colorType = PNG_COLOR_TYPE_PALETTE;
            png.bitDepth = depth;
            for (const core::ColorBgra& c : img.palette) {
                png.palette.push_back({c.r, c.g, c.b});
            }
            if (img.transparentIndex >= 0) {
                png.trns.assign(std::size_t(img.transparentIndex) + 1, 255);
                png.trns.back() = 0;
            }
            png.rowBytes = saveopt::packedRowBytes(size.width, depth);
            png.rows.resize(png.rowBytes * std::size_t(size.height));
            for (int y = 0; y < size.height; ++y) {
                saveopt::packIndices(img.indices.data() + std::size_t(y) * w, size.width, depth,
                                     png.rows.data() + std::size_t(y) * png.rowBytes);
            }
        }
        Bytes out;
        std::string error;
        if (!writePng(png, out, error)) {
            throw FormatError("PNG could not be created (" + error + ").");
        }
        return out;
    }
};

} // namespace

std::unique_ptr<FileType> createPngFileType() { return std::make_unique<PngFileType>(); }

} // namespace zen::io
