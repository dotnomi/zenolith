// SPDX-License-Identifier: GPL-3.0-or-later
// BMP, fully self-implemented.
// Reading: header variants Core/Info/V2–V5, 1/4/8 bit with palette, 16/24/32 bit, BI_BITFIELDS.
// Writing: 1/4/8 bit with palette, 24 bit, or 32 bit with alpha channel (BITMAPV5HEADER).
#include <zen/core/Compositor.h>
#include <zen/io/FileTypeRegistry.h>
#include <zen/io/SaveOptions.h>

#include <algorithm>
#include <bit>
#include <cmath>
#include <new>

namespace zen::io {

namespace {

constexpr std::uint32_t kBiRgb = 0;
constexpr std::uint32_t kBiRle8 = 1;
constexpr std::uint32_t kBiRle4 = 2;
constexpr std::uint32_t kBiBitfields = 3;
constexpr std::uint32_t kBiAlphaBitfields = 6;
constexpr double kInchesPerMeter = 0.0254;
const std::vector<int> kDepths{32, 24, 8, 4, 1};

class Reader {
public:
    explicit Reader(ByteSpan data) : m_data(data) {}

    [[nodiscard]] std::uint32_t u8(std::size_t off) const {
        need(off, 1);
        return m_data[off];
    }
    [[nodiscard]] std::uint32_t u16(std::size_t off) const {
        need(off, 2);
        return m_data[off] | (std::uint32_t{m_data[off + 1]} << 8);
    }
    [[nodiscard]] std::uint32_t u32(std::size_t off) const {
        need(off, 4);
        return m_data[off] | (std::uint32_t{m_data[off + 1]} << 8) | (std::uint32_t{m_data[off + 2]} << 16) |
               (std::uint32_t{m_data[off + 3]} << 24);
    }
    [[nodiscard]] std::int32_t s32(std::size_t off) const { return static_cast<std::int32_t>(u32(off)); }

private:
    void need(std::size_t off, std::size_t len) const {
        if (off > m_data.size() || len > m_data.size() - off) {
            throw FormatError("The BMP file is incomplete.");
        }
    }
    ByteSpan m_data;
};

/// Scale a channel from a bit mask value to 0–255.
struct Channel {
    std::uint32_t mask = 0;
    int shift = 0;
    std::uint32_t max = 0;

    explicit Channel(std::uint32_t m) : mask(m) {
        if (m != 0) {
            shift = std::countr_zero(m);
            max = m >> shift;
            // Non-contiguous masks are treated like their highest contiguous bits.
            max = (std::uint32_t{1} << std::min(31, std::bit_width(max))) - 1;
        }
    }

    [[nodiscard]] std::uint8_t extract(std::uint32_t value, std::uint8_t fallback) const {
        if (mask == 0 || max == 0) {
            return fallback;
        }
        const std::uint64_t v = (value & mask) >> shift;
        return static_cast<std::uint8_t>((v * 255 + max / 2) / max);
    }
};

void putU16(Bytes& out, std::uint32_t v) {
    out.push_back(static_cast<std::uint8_t>(v));
    out.push_back(static_cast<std::uint8_t>(v >> 8));
}

void putU32(Bytes& out, std::uint32_t v) {
    putU16(out, v & 0xFFFF);
    putU16(out, v >> 16);
}

/// RLE8/RLE4 (BI_RLE8, BI_RLE4). Skipped pixels stay transparent ⚠︎.
std::unique_ptr<core::Document> decodeRle(ByteSpan data, std::uint32_t offset, int w, int h, std::uint32_t bpp,
                                          const std::vector<core::ColorBgra>& palette, bool topDown, double dpiX,
                                          double dpiY) {
    std::vector<core::ColorBgra> pixels(std::size_t(w) * std::size_t(h), core::ColorBgra{0, 0, 0, 0});
    std::size_t pos = offset;
    auto next = [&]() -> std::uint8_t {
        if (pos >= data.size()) {
            throw FormatError("The BMP file is incomplete.");
        }
        return data[pos++];
    };
    int x = 0, y = 0; // y counts file rows
    auto put = [&](int index) {
        if (x < w && y < h) {
            const int row = topDown ? y : h - 1 - y;
            pixels[std::size_t(row) * std::size_t(w) + std::size_t(x)] =
                index < int(palette.size()) ? palette[std::size_t(index)] : core::ColorBgra::black();
        }
        ++x;
    };
    while (y < h) {
        const std::uint8_t count = next();
        const std::uint8_t value = next();
        if (count > 0) {
            for (int i = 0; i < count; ++i) {
                put(bpp == 8 ? value : ((i & 1) ? (value & 0x0F) : (value >> 4)));
            }
            continue;
        }
        if (value == 0) { // end of line
            x = 0;
            ++y;
        } else if (value == 1) { // end of bitmap
            break;
        } else if (value == 2) { // delta
            x += next();
            y += next();
        } else { // uncompressed run, padded to 16 bits
            const int n = value;
            const int bytes = bpp == 8 ? n : (n + 1) / 2;
            std::uint8_t b = 0;
            for (int i = 0; i < n; ++i) {
                if (bpp == 8) {
                    put(next());
                } else {
                    if ((i & 1) == 0) {
                        b = next();
                    }
                    put((i & 1) ? (b & 0x0F) : (b >> 4));
                }
            }
            if (bytes & 1) {
                next();
            }
        }
    }
    return documentFromPixels({w, h}, pixels.data(), dpiX, dpiY);
}

class BmpFileType final : public FileType {
public:
    FileTypeInfo info() const override {
        return {"bmp", "BMP", {"bmp", "dib", "rle"}, {"image/bmp", "image/x-bmp"}, false, true};
    }

    bool matchesSignature(ByteSpan head) const override {
        return head.size() >= 18 && head[0] == 'B' && head[1] == 'M';
    }

    std::unique_ptr<core::Document> load(ByteSpan data) const override {
        const Reader r(data);
        if (!matchesSignature(data)) {
            throw FormatError("The file is not a BMP file.");
        }
        const std::uint32_t pixelOffset = r.u32(10);
        const std::uint32_t headerSize = r.u32(14);

        std::int64_t width = 0;
        std::int64_t height = 0;
        std::uint32_t bpp = 0;
        std::uint32_t compression = kBiRgb;
        std::uint32_t colorsUsed = 0;
        double dpiX = 0;
        double dpiY = 0;
        std::uint32_t masks[4] = {0, 0, 0, 0};
        bool hasMasks = false;
        std::size_t paletteEntry = 4;

        if (headerSize == 12) { // BITMAPCOREHEADER
            width = r.u16(18);
            height = static_cast<std::int16_t>(r.u16(20));
            bpp = r.u16(24);
            paletteEntry = 3;
        } else if (headerSize >= 40 && headerSize <= 124) {
            width = r.s32(18);
            height = r.s32(22);
            bpp = r.u16(28);
            compression = r.u32(30);
            const std::int32_t ppmX = r.s32(38);
            const std::int32_t ppmY = r.s32(42);
            dpiX = ppmX > 0 ? ppmX * kInchesPerMeter : 0;
            dpiY = ppmY > 0 ? ppmY * kInchesPerMeter : 0;
            colorsUsed = r.u32(46);
            if (compression == kBiBitfields || compression == kBiAlphaBitfields) {
                hasMasks = true;
                // With BITMAPINFOHEADER the masks follow the header; from V2 on they are inside it.
                const int count = (headerSize >= 56 || compression == kBiAlphaBitfields) ? 4 : 3;
                for (int i = 0; i < count; ++i) {
                    masks[i] = r.u32(54 + static_cast<std::size_t>(i) * 4);
                }
            }
        } else {
            throw FormatError("This BMP variant is not supported.");
        }

        const bool topDown = height < 0;
        height = std::abs(height);
        checkImageSize(width, height);
        const bool rle = (compression == kBiRle8 && bpp == 8) || (compression == kBiRle4 && bpp == 4);
        if (!rle && compression != kBiRgb && compression != kBiBitfields && compression != kBiAlphaBitfields) {
            throw FormatError("Compressed BMP files (RLE, JPEG, PNG) are not supported yet.");
        }
        if (bpp != 1 && bpp != 4 && bpp != 8 && bpp != 16 && bpp != 24 && bpp != 32) {
            throw FormatError("This BMP bit depth is not supported.");
        }
        if (hasMasks && bpp != 16 && bpp != 32) {
            throw FormatError("The BMP file is damaged (bit masks with wrong bit depth).");
        }

        std::vector<core::ColorBgra> palette;
        if (bpp <= 8) {
            const std::uint32_t maxColors = 1u << bpp;
            const std::uint32_t count = (colorsUsed == 0 || colorsUsed > maxColors) ? maxColors : colorsUsed;
            const std::size_t paletteOffset = 14 + headerSize;
            for (std::uint32_t i = 0; i < count; ++i) {
                const std::size_t off = paletteOffset + i * paletteEntry;
                palette.push_back({static_cast<std::uint8_t>(r.u8(off)), static_cast<std::uint8_t>(r.u8(off + 1)),
                                   static_cast<std::uint8_t>(r.u8(off + 2)), 255});
            }
        }
        if (!hasMasks) {
            if (bpp == 16) {
                masks[0] = 0x7C00;
                masks[1] = 0x03E0;
                masks[2] = 0x001F;
            } else if (bpp == 32) {
                masks[0] = 0x00FF0000;
                masks[1] = 0x0000FF00;
                masks[2] = 0x000000FF;
                masks[3] = 0xFF000000;
            }
        }

        if (rle) {
            return decodeRle(data, pixelOffset, int(width), int(height), bpp, palette, topDown, dpiX, dpiY);
        }
        const std::int64_t stride = ((width * bpp + 31) / 32) * 4;
        if (static_cast<std::uint64_t>(pixelOffset) + static_cast<std::uint64_t>(stride * height) > data.size()) {
            throw FormatError("The BMP file is incomplete.");
        }

        const int w = static_cast<int>(width);
        const int h = static_cast<int>(height);
        std::vector<core::ColorBgra> pixels;
        try {
            pixels.resize(static_cast<std::size_t>(w) * static_cast<std::size_t>(h));
        } catch (const std::bad_alloc&) {
            throw FormatError("Not enough memory for this image.");
        }

        const Channel red(masks[0]), green(masks[1]), blue(masks[2]), alpha(masks[3]);
        bool anyAlpha = false;
        for (int y = 0; y < h; ++y) {
            const int fileRow = topDown ? y : h - 1 - y;
            const std::uint8_t* row = data.data() + pixelOffset + static_cast<std::size_t>(fileRow) * stride;
            core::ColorBgra* dst = pixels.data() + static_cast<std::ptrdiff_t>(y) * w;
            for (int x = 0; x < w; ++x) {
                switch (bpp) {
                case 1:
                case 4:
                case 8: {
                    const int bitPos = x * static_cast<int>(bpp);
                    const std::uint8_t byte = row[bitPos / 8];
                    const int shift = 8 - static_cast<int>(bpp) - (bitPos % 8);
                    const std::uint32_t index = (byte >> shift) & ((1u << bpp) - 1);
                    dst[x] = index < palette.size() ? palette[index] : core::ColorBgra::black();
                    break;
                }
                case 24:
                    dst[x] = {row[x * 3], row[x * 3 + 1], row[x * 3 + 2], 255};
                    break;
                case 16:
                case 32: {
                    const std::size_t bytes = bpp / 8;
                    std::uint32_t v = 0;
                    for (std::size_t b = 0; b < bytes; ++b) {
                        v |= std::uint32_t{row[x * bytes + b]} << (8 * b);
                    }
                    dst[x] = {blue.extract(v, 0), green.extract(v, 0), red.extract(v, 0), alpha.extract(v, 255)};
                    anyAlpha = anyAlpha || dst[x].a != 0;
                    break;
                }
                default:
                    break;
                }
            }
        }
        // Many programs write 32-bit BI_RGB with alpha = 0 → treat it as opaque then.
        if (bpp == 32 && compression == kBiRgb && !anyAlpha) {
            for (auto& c : pixels) {
                c.a = 255;
            }
        }
        return documentFromPixels({w, h}, pixels.data(), dpiX, dpiY);
    }

    PropertySchema saveOptions() const override {
        PropertySchema s{saveopt::bitDepth(kDepths)};
        saveopt::addQuantizer(s, false, "bitDepth", saveopt::indexedEntries(kDepths));
        s.push_back(saveopt::convertToSrgb());
        return s;
    }

    Bytes save(const core::Document& document, const PropertyValues& options) const override {
        const PropertyValues v = resolvedOptions(options);
        std::vector<core::ColorBgra> pixels = core::flatten(document);
        const int w = document.size().width;
        const int h = document.size().height;
        const bool anyAlpha = std::ranges::any_of(pixels, [](const core::ColorBgra& c) { return c.a != 255; });
        int depth = saveopt::chosenDepth(v, kDepths);
        if (depth == 0) {
            depth = core::autoBitDepth(pixels.data(), pixels.size());
            if (depth == 8 && anyAlpha) {
                depth = 32; // palette without transparency
            }
        }
        if (depth != 32) {
            saveopt::flattenOnWhite(pixels);
        }
        const bool opaque = depth != 32;
        const std::uint32_t bpp = std::uint32_t(depth);
        core::IndexedImage indexed;
        if (depth <= 8) {
            indexed = core::quantize(pixels.data(), w, h, saveopt::quantizeOptions(v, 1 << depth, false));
        }
        const std::uint32_t paletteBytes = depth <= 8 ? std::uint32_t(indexed.palette.size()) * 4 : 0;
        const std::uint32_t headerSize = opaque ? 40 : 124;
        const std::uint64_t stride = ((static_cast<std::uint64_t>(w) * bpp + 31) / 32) * 4;
        const std::uint64_t imageSize = stride * static_cast<std::uint64_t>(h);
        const std::uint64_t fileSize = 14 + headerSize + paletteBytes + imageSize;
        if (fileSize > 0xFFFFFFFFu) {
            throw FormatError("The image is too large for the BMP format.");
        }
        const auto ppmX = static_cast<std::uint32_t>(std::lround(document.dpiX() / kInchesPerMeter));
        const auto ppmY = static_cast<std::uint32_t>(std::lround(document.dpiY() / kInchesPerMeter));

        Bytes out;
        out.reserve(static_cast<std::size_t>(fileSize));
        out.push_back('B');
        out.push_back('M');
        putU32(out, static_cast<std::uint32_t>(fileSize));
        putU32(out, 0);
        putU32(out, 14 + headerSize + paletteBytes);
        putU32(out, headerSize);
        putU32(out, static_cast<std::uint32_t>(w));
        putU32(out, static_cast<std::uint32_t>(h)); // positive = bottom-up
        putU16(out, 1);
        putU16(out, bpp);
        putU32(out, opaque ? kBiRgb : kBiBitfields);
        putU32(out, static_cast<std::uint32_t>(imageSize));
        putU32(out, ppmX);
        putU32(out, ppmY);
        putU32(out, depth <= 8 ? std::uint32_t(indexed.palette.size()) : 0);
        putU32(out, 0);
        if (!opaque) {
            putU32(out, 0x00FF0000); // red
            putU32(out, 0x0000FF00); // green
            putU32(out, 0x000000FF); // blue
            putU32(out, 0xFF000000); // Alpha
            putU32(out, 0x73524742); // LCS_sRGB
            out.insert(out.end(), 36 + 12, 0); // endpoints + gamma (unused for sRGB)
            putU32(out, 4);                    // LCS_GM_IMAGES
            putU32(out, 0);                    // profile data
            putU32(out, 0);                    // profile size
            putU32(out, 0);                    // reserved
        }
        for (const core::ColorBgra& c : indexed.palette) {
            out.push_back(c.b);
            out.push_back(c.g);
            out.push_back(c.r);
            out.push_back(0);
        }
        std::vector<std::uint8_t> row(static_cast<std::size_t>(stride), 0);
        for (int y = h - 1; y >= 0; --y) {
            std::fill(row.begin(), row.end(), std::uint8_t(0));
            const std::size_t first = static_cast<std::size_t>(y) * static_cast<std::size_t>(w);
            if (depth <= 8) {
                saveopt::packIndices(indexed.indices.data() + first, w, depth, row.data());
            } else {
                const std::size_t channels = bpp / 8;
                for (int x = 0; x < w; ++x) {
                    const core::ColorBgra& c = pixels[first + std::size_t(x)];
                    std::uint8_t* p = row.data() + std::size_t(x) * channels;
                    p[0] = c.b;
                    p[1] = c.g;
                    p[2] = c.r;
                    if (channels == 4) {
                        p[3] = c.a;
                    }
                }
            }
            out.insert(out.end(), row.begin(), row.end());
        }
        return out;
    }
};

} // namespace

std::unique_ptr<FileType> createBmpFileType() { return std::make_unique<BmpFileType>(); }

} // namespace zen::io
