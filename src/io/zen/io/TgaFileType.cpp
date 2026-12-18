// SPDX-License-Identifier: GPL-3.0-or-later
// TGA (Truevision), fully self-implemented.
// Reading: types 1/2/3 and RLE 9/10/11, 8/15/16/24/32 bit, color map, both origins.
// Writing like the original's dialog: 24 or 32 bit, optional RLE, TGA 2.0 footer.
#include <zen/core/Compositor.h>
#include <zen/io/FileTypeRegistry.h>
#include <zen/io/SaveOptions.h>

#include <algorithm>
#include <cstring>

namespace zen::io {

namespace {

const std::vector<int> kDepths{32, 24};

class Cursor {
public:
    explicit Cursor(ByteSpan data, std::size_t pos = 0) : m_data(data), m_pos(pos) {}
    std::uint8_t u8() {
        if (m_pos >= m_data.size()) {
            throw FormatError("The TGA file is incomplete.");
        }
        return m_data[m_pos++];
    }
    std::uint16_t u16() {
        const std::uint16_t lo = u8();
        return std::uint16_t(lo | (std::uint16_t(u8()) << 8));
    }
    void skip(std::size_t n) {
        if (n > m_data.size() - m_pos) {
            throw FormatError("The TGA file is incomplete.");
        }
        m_pos += n;
    }

private:
    ByteSpan m_data;
    std::size_t m_pos;
};

core::ColorBgra decodePixel(const std::uint8_t* p, int bits, bool grayscale, bool alphaBits) {
    if (grayscale) {
        const std::uint8_t g = p[0];
        return {g, g, g, bits == 16 ? p[1] : std::uint8_t(255)};
    }
    switch (bits) {
    case 15:
    case 16: {
        const std::uint16_t v = std::uint16_t(p[0] | (p[1] << 8));
        auto expand = [](int x) { return std::uint8_t((x << 3) | (x >> 2)); };
        const std::uint8_t a = (bits == 16 && alphaBits) ? ((v & 0x8000) ? 255 : 0) : 255;
        return {expand(v & 31), expand((v >> 5) & 31), expand((v >> 10) & 31), a};
    }
    case 24:
        return {p[0], p[1], p[2], 255};
    case 32:
        return {p[0], p[1], p[2], alphaBits ? p[3] : std::uint8_t(255)};
    default:
        return {0, 0, 0, 255};
    }
}

class TgaFileType final : public FileType {
public:
    FileTypeInfo info() const override {
        return {"tga", "TGA", {"tga"}, {"image/x-tga", "image/x-targa"}, false, true};
    }

    // TGA has no signature at the start: detection by extension only.
    bool matchesSignature(ByteSpan /*head*/) const override { return false; }

    PropertySchema saveOptions() const override {
        return {saveopt::bitDepth(kDepths), saveopt::convertToSrgb(),
                Property::flag("rle", "Compress (RLE)", true)};
    }

    std::unique_ptr<core::Document> load(ByteSpan data) const override {
        Cursor c(data);
        const std::uint8_t idLength = c.u8();
        const std::uint8_t colorMapType = c.u8();
        const std::uint8_t type = c.u8();
        const std::uint16_t mapFirst = c.u16();
        const std::uint16_t mapLength = c.u16();
        const std::uint8_t mapBits = c.u8();
        c.skip(4); // origin x/y
        const int w = c.u16();
        const int h = c.u16();
        const int bits = c.u8();
        const std::uint8_t descriptor = c.u8();
        checkImageSize(w, h);
        const bool rle = type >= 9 && type <= 11;
        const int base = rle ? type - 8 : type;
        if (base < 1 || base > 3) {
            throw FormatError("This TGA type is not supported.");
        }
        const bool mapped = base == 1;
        const bool gray = base == 3;
        if ((mapped && bits != 8 && bits != 16) || (gray && bits != 8 && bits != 16) ||
            (!mapped && !gray && bits != 15 && bits != 16 && bits != 24 && bits != 32)) {
            throw FormatError("This TGA bit depth is not supported.");
        }
        const bool alphaBits = (descriptor & 0x0F) != 0;
        c.skip(idLength);
        std::vector<core::ColorBgra> map;
        if (colorMapType == 1) {
            const int entryBytes = (mapBits + 7) / 8;
            std::uint8_t tmp[4] = {0, 0, 0, 0};
            for (int i = 0; i < mapLength; ++i) {
                for (int b = 0; b < entryBytes; ++b) {
                    tmp[b] = c.u8();
                }
                map.push_back(decodePixel(tmp, mapBits == 15 ? 15 : mapBits, false, mapBits == 32 || mapBits == 16));
            }
        } else if (mapped) {
            throw FormatError("The TGA file is damaged (color map missing).");
        }
        const int bytesPerPixel = (bits + 7) / 8;
        const std::size_t count = std::size_t(w) * std::size_t(h);
        std::vector<core::ColorBgra> raw(count);
        std::uint8_t px[4] = {0, 0, 0, 0};
        auto readPixel = [&]() -> core::ColorBgra {
            for (int b = 0; b < bytesPerPixel; ++b) {
                px[b] = c.u8();
            }
            if (mapped) {
                const int idx = (bits == 8 ? px[0] : (px[0] | (px[1] << 8))) - mapFirst;
                return idx >= 0 && idx < int(map.size()) ? map[std::size_t(idx)] : core::ColorBgra::black();
            }
            return decodePixel(px, bits, gray, alphaBits);
        };
        for (std::size_t i = 0; i < count;) {
            if (!rle) {
                raw[i++] = readPixel();
                continue;
            }
            const std::uint8_t header = c.u8();
            const std::size_t n = std::min<std::size_t>((header & 0x7F) + 1, count - i);
            if (header & 0x80) {
                const core::ColorBgra v = readPixel();
                std::fill_n(raw.begin() + std::ptrdiff_t(i), n, v);
                i += n;
            } else {
                for (std::size_t k = 0; k < n; ++k) {
                    raw[i++] = readPixel();
                }
            }
        }
        // Origin: bit 5 = top, bit 4 = right
        const bool topDown = (descriptor & 0x20) != 0;
        const bool rightToLeft = (descriptor & 0x10) != 0;
        std::vector<core::ColorBgra> pixels(count);
        for (int y = 0; y < h; ++y) {
            const int sy = topDown ? y : h - 1 - y;
            for (int x = 0; x < w; ++x) {
                const int sx = rightToLeft ? w - 1 - x : x;
                pixels[std::size_t(y) * std::size_t(w) + std::size_t(x)] =
                    raw[std::size_t(sy) * std::size_t(w) + std::size_t(sx)];
            }
        }
        // Some programs set alpha bits but write only 0: treat as opaque then
        if (alphaBits && bits == 32 && std::ranges::all_of(pixels, [](const core::ColorBgra& p) { return p.a == 0; })) {
            for (auto& p : pixels) {
                p.a = 255;
            }
        }
        return documentFromPixels({w, h}, pixels.data(), 96, 96);
    }

    Bytes save(const core::Document& document, const PropertyValues& options) const override {
        const PropertyValues v = resolvedOptions(options);
        std::vector<core::ColorBgra> pixels = core::flatten(document);
        const core::Size size = document.size();
        if (size.width > 0xFFFF || size.height > 0xFFFF) {
            throw FormatError("The image is too large for the TGA format.");
        }
        int depth = saveopt::chosenDepth(v, kDepths);
        if (depth == 0) {
            depth = std::ranges::all_of(pixels, [](const core::ColorBgra& c) { return c.a == 255; }) ? 24 : 32;
        }
        if (depth == 24) {
            saveopt::flattenOnWhite(pixels);
        }
        const bool rle = v.flag("rle");
        const std::size_t bpp = std::size_t(depth / 8);
        Bytes out;
        out.reserve(18 + pixels.size() * bpp + 26);
        const std::uint8_t header[18] = {0, 0, std::uint8_t(rle ? 10 : 2), 0, 0, 0, 0, 0, 0, 0, 0, 0,
                                         std::uint8_t(size.width & 0xFF), std::uint8_t(size.width >> 8),
                                         std::uint8_t(size.height & 0xFF), std::uint8_t(size.height >> 8),
                                         std::uint8_t(depth), std::uint8_t(depth == 32 ? 8 : 0)};
        out.insert(out.end(), header, header + 18);
        auto putPixel = [&](const core::ColorBgra& c) {
            out.push_back(c.b);
            out.push_back(c.g);
            out.push_back(c.r);
            if (bpp == 4) {
                out.push_back(c.a);
            }
        };
        auto same = [&](const core::ColorBgra& a, const core::ColorBgra& b) {
            return a.b == b.b && a.g == b.g && a.r == b.r && (bpp == 3 || a.a == b.a);
        };
        // Rows bottom-up (default origin); RLE packets end at each row
        for (int y = size.height - 1; y >= 0; --y) {
            const core::ColorBgra* row = pixels.data() + std::size_t(y) * std::size_t(size.width);
            if (!rle) {
                for (int x = 0; x < size.width; ++x) {
                    putPixel(row[x]);
                }
                continue;
            }
            int x = 0;
            while (x < size.width) {
                int run = 1;
                while (x + run < size.width && run < 128 && same(row[x + run], row[x])) {
                    ++run;
                }
                if (run > 1) {
                    out.push_back(std::uint8_t(0x80 | (run - 1)));
                    putPixel(row[x]);
                    x += run;
                    continue;
                }
                int literal = 1;
                while (x + literal < size.width && literal < 128 &&
                       !(x + literal + 1 < size.width && same(row[x + literal], row[x + literal + 1]))) {
                    ++literal;
                }
                out.push_back(std::uint8_t(literal - 1));
                for (int k = 0; k < literal; ++k) {
                    putPixel(row[x + k]);
                }
                x += literal;
            }
        }
        // TGA 2.0 footer without extension and developer area
        for (int i = 0; i < 8; ++i) {
            out.push_back(0);
        }
        const char footer[] = "TRUEVISION-XFILE.";
        out.insert(out.end(), footer, footer + sizeof footer);
        return out;
    }
};

} // namespace

std::unique_ptr<FileType> createTgaFileType() { return std::make_unique<TgaFileType>(); }

} // namespace zen::io
