// SPDX-License-Identifier: GPL-3.0-or-later
// DirectDraw Surface (DDS), fully self-implemented.
// Reading: DX9 headers (bit masks, luminance, alpha, FourCC DXT1–5, RXGB, ATI1/2, BC4U/S, BC5U/S,
// R32F) and DX10 headers (BC1–BC5, BC7, 8-bit formats). For cube maps the six faces are
// assembled into a horizontal cross; mipmaps are skipped.
// Writing with the format list and the options of the original's 5.2 dialog.
// Not supported yet: BC6H ⚠︎.
#include <zen/core/Compositor.h>
#include <zen/core/Resample.h>
#include <zen/io/Bcn.h>
#include <zen/io/FileTypeRegistry.h>

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstring>

namespace zen::io {

namespace {

constexpr std::uint32_t kMagic = 0x20534444; // "DDS "
constexpr std::uint32_t kDdsdCaps = 0x1, kDdsdHeight = 0x2, kDdsdWidth = 0x4, kDdsdPitch = 0x8,
                        kDdsdPixelFormat = 0x1000, kDdsdMipMapCount = 0x20000, kDdsdLinearSize = 0x80000;
constexpr std::uint32_t kPfAlphaPixels = 0x1, kPfAlpha = 0x2, kPfFourCc = 0x4, kPfRgb = 0x40,
                        kPfLuminance = 0x20000, kPfBumpDuDv = 0x80000;
constexpr std::uint32_t kCapsComplex = 0x8, kCapsTexture = 0x1000, kCapsMipMap = 0x400000;
constexpr std::uint32_t kCaps2Cubemap = 0x200, kCaps2AllFaces = 0xFC00;

constexpr std::uint32_t fourCc(const char (&s)[5]) {
    return std::uint32_t(std::uint8_t(s[0])) | (std::uint32_t(std::uint8_t(s[1])) << 8) |
           (std::uint32_t(std::uint8_t(s[2])) << 16) | (std::uint32_t(std::uint8_t(s[3])) << 24);
}

// DXGI formats
enum Dxgi : std::uint32_t {
    R32Float = 41,
    R8G8Unorm = 49,
    R8G8Snorm = 51,
    R8Unorm = 61,
    A8Unorm = 65,
    R8G8B8A8Unorm = 28,
    R8G8B8A8Srgb = 29,
    Bc1Unorm = 71,
    Bc1Srgb = 72,
    Bc2Unorm = 74,
    Bc2Srgb = 75,
    Bc3Unorm = 77,
    Bc3Srgb = 78,
    Bc4Unorm = 80,
    Bc4Snorm = 81,
    Bc5Unorm = 83,
    Bc5Snorm = 84,
    B5G6R5 = 85,
    B5G5R5A1 = 86,
    B8G8R8A8Unorm = 87,
    B8G8R8X8Unorm = 88,
    B8G8R8A8Srgb = 91,
    B8G8R8X8Srgb = 93,
    Bc6hUf16 = 95,
    Bc6hSf16 = 96,
    Bc7Unorm = 98,
    Bc7Srgb = 99,
    B4G4R4A4 = 115,
};

/// How the pixels are stored.
enum class Codec : std::uint8_t {
    Bc1,
    Bc2,
    Bc3,
    Bc3Rxgb,
    Bc4,
    Bc4Signed,
    Bc5,
    Bc5Signed,
    Bc6h,
    Bc7,
    Masks,     ///< uncompressed with bit masks (DX9) or an equivalent DXGI format
    Luminance, ///< L8
    LumAlpha,  ///< A8L8
    Alpha8,
    DuDv,      ///< V8U8, signed
    R32F,
};

struct Layout {
    Codec codec = Codec::Masks;
    int bits = 32;
    std::uint32_t masks[4] = {0, 0, 0, 0}; ///< R, G, B, A
};

/// An entry of the format list of the original's dialog.
struct SaveFormat {
    const char* label;
    Layout layout;
    std::uint32_t fourcc = 0; ///< DX9 header with FourCC (0 = bit masks or DX10)
    std::uint32_t dxgi = 0;   ///< DX10 header
};

const std::vector<SaveFormat>& saveFormats() {
    static const std::vector<SaveFormat> formats{
        {"BC1 (Linear, DXT1)", {Codec::Bc1}, fourCc("DXT1"), 0},
        {"BC1 (sRGB, DX 10+)", {Codec::Bc1}, 0, Bc1Srgb},
        {"BC2 (Linear, DXT3)", {Codec::Bc2}, fourCc("DXT3"), 0},
        {"BC2 (sRGB, DX 10+)", {Codec::Bc2}, 0, Bc2Srgb},
        {"BC3 (Linear, DXT5)", {Codec::Bc3}, fourCc("DXT5"), 0},
        {"BC3 (sRGB, DX 10+)", {Codec::Bc3}, 0, Bc3Srgb},
        {"BC3 (Linear, RXGB)", {Codec::Bc3Rxgb}, fourCc("RXGB"), 0},
        {"BC4 (Linear, Unsigned)", {Codec::Bc4}, fourCc("BC4U"), 0},
        {"BC4 (Linear, Unsigned, ATI1)", {Codec::Bc4}, fourCc("ATI1"), 0},
        {"BC5 (Linear, Unsigned)", {Codec::Bc5}, fourCc("BC5U"), 0},
        {"BC5 (Linear, Unsigned, ATI2)", {Codec::Bc5}, fourCc("ATI2"), 0},
        {"BC5 (Linear, Signed)", {Codec::Bc5Signed}, fourCc("BC5S"), 0},
        {"BC6H (Linear, Unsigned, DX 11+)", {Codec::Bc6h}, 0, Bc6hUf16},
        {"BC7 (Linear, DX 11+)", {Codec::Bc7}, 0, Bc7Unorm},
        {"BC7 (sRGB, DX 11+)", {Codec::Bc7}, 0, Bc7Srgb},
        {"B8G8R8A8 (Linear, A8R8G8B8)", {Codec::Masks, 32, {0x00FF0000, 0x0000FF00, 0x000000FF, 0xFF000000}}, 0, 0},
        {"B8G8R8A8 (sRGB, DX 10+)", {Codec::Masks, 32, {0x00FF0000, 0x0000FF00, 0x000000FF, 0xFF000000}}, 0, B8G8R8A8Srgb},
        {"B8G8R8X8 (Linear, X8R8G8B8)", {Codec::Masks, 32, {0x00FF0000, 0x0000FF00, 0x000000FF, 0}}, 0, 0},
        {"B8G8R8X8 (sRGB, DX 10+)", {Codec::Masks, 32, {0x00FF0000, 0x0000FF00, 0x000000FF, 0}}, 0, B8G8R8X8Srgb},
        {"R8G8B8A8 (Linear, A8B8G8R8)", {Codec::Masks, 32, {0x000000FF, 0x0000FF00, 0x00FF0000, 0xFF000000}}, 0, 0},
        {"R8G8B8A8 (sRGB, DX 10+)", {Codec::Masks, 32, {0x000000FF, 0x0000FF00, 0x00FF0000, 0xFF000000}}, 0, R8G8B8A8Srgb},
        {"R8G8B8X8 (Linear, X8B8G8R8)", {Codec::Masks, 32, {0x000000FF, 0x0000FF00, 0x00FF0000, 0}}, 0, 0},
        {"B5G5R5A1 (Linear, A1R5G5B5)", {Codec::Masks, 16, {0x7C00, 0x03E0, 0x001F, 0x8000}}, 0, 0},
        {"B4G4R4A4 (Linear, A4R4G4B4)", {Codec::Masks, 16, {0x0F00, 0x00F0, 0x000F, 0xF000}}, 0, 0},
        {"B5G6R5 (Linear, R5G6B5)", {Codec::Masks, 16, {0xF800, 0x07E0, 0x001F, 0}}, 0, 0},
        {"B8G8R8 (Linear, R8G8B8)", {Codec::Masks, 24, {0x00FF0000, 0x0000FF00, 0x000000FF, 0}}, 0, 0},
        {"R8 (Linear, Unsigned, L8)", {Codec::Luminance, 8}, 0, 0},
        {"R8G8 (Linear, Unsigned, A8L8)", {Codec::LumAlpha, 16}, 0, 0},
        {"R8G8 (Linear, Signed, V8U8)", {Codec::DuDv, 16}, 0, 0},
        {"R32 (Linear, Float)", {Codec::R32F, 32}, 114, 0},
    };
    return formats;
}

constexpr int kDefaultFormat = 15; // B8G8R8A8 (Linear, A8R8G8B8)

bool isBlockCodec(Codec c) { return c <= Codec::Bc7; }
int blockBytes(Codec c) {
    return (c == Codec::Bc1 || c == Codec::Bc4 || c == Codec::Bc4Signed) ? 8 : 16;
}

// --- Reading ---------------------------------------------------------------------------------

class Reader {
public:
    explicit Reader(ByteSpan data) : m_data(data) {}
    [[nodiscard]] std::uint32_t u32(std::size_t off) const {
        need(off, 4);
        return std::uint32_t(m_data[off]) | (std::uint32_t(m_data[off + 1]) << 8) |
               (std::uint32_t(m_data[off + 2]) << 16) | (std::uint32_t(m_data[off + 3]) << 24);
    }
    void need(std::size_t off, std::size_t n) const {
        if (off > m_data.size() || n > m_data.size() - off) {
            throw FormatError("The DDS file is incomplete.");
        }
    }
    [[nodiscard]] const std::uint8_t* at(std::size_t off) const { return m_data.data() + off; }

private:
    ByteSpan m_data;
};

/// Scale a bit mask value to 0–255.
std::uint8_t maskValue(std::uint32_t pixel, std::uint32_t mask) {
    if (mask == 0) {
        return 0;
    }
    const int shift = std::countr_zero(mask);
    const std::uint32_t max = mask >> shift;
    const std::uint32_t v = (pixel & mask) >> shift;
    return std::uint8_t((v * 255 + max / 2) / max);
}

/// Size of a surface (mip level) in bytes.
std::size_t surfaceBytes(const Layout& l, int w, int h) {
    if (isBlockCodec(l.codec)) {
        return std::size_t((w + 3) / 4) * std::size_t((h + 3) / 4) * std::size_t(blockBytes(l.codec));
    }
    return std::size_t(w) * std::size_t(h) * std::size_t(l.bits / 8);
}

std::vector<core::ColorBgra> decodeSurface(const Reader& r, std::size_t off, const Layout& l, int w, int h) {
    r.need(off, surfaceBytes(l, w, h));
    std::vector<core::ColorBgra> out(std::size_t(w) * std::size_t(h));
    const std::uint8_t* src = r.at(off);
    if (isBlockCodec(l.codec)) {
        if (l.codec == Codec::Bc6h) {
            throw FormatError("BC6H-compressed DDS files are not supported yet.");
        }
        const int bw = (w + 3) / 4, bh = (h + 3) / 4;
        const int bytes = blockBytes(l.codec);
        bcn::Block block;
        bcn::Channel ch1, ch2;
        for (int by = 0; by < bh; ++by) {
            for (int bx = 0; bx < bw; ++bx, src += bytes) {
                switch (l.codec) {
                case Codec::Bc1:
                    bcn::decodeBc1(src, block);
                    break;
                case Codec::Bc2:
                    bcn::decodeBc2(src, block);
                    break;
                case Codec::Bc3:
                case Codec::Bc3Rxgb:
                    bcn::decodeBc3(src, block);
                    if (l.codec == Codec::Bc3Rxgb) {
                        for (auto& c : block) {
                            c.r = c.a;
                            c.a = 255;
                        }
                    }
                    break;
                case Codec::Bc4:
                case Codec::Bc4Signed:
                    bcn::decodeBc4(src, ch1, l.codec == Codec::Bc4Signed);
                    for (int i = 0; i < 16; ++i) {
                        const std::uint8_t v = ch1[std::size_t(i)];
                        block[std::size_t(i)] = {v, v, v, 255};
                    }
                    break;
                case Codec::Bc5:
                case Codec::Bc5Signed:
                    bcn::decodeBc4(src, ch1, l.codec == Codec::Bc5Signed);
                    bcn::decodeBc4(src + 8, ch2, l.codec == Codec::Bc5Signed);
                    // blue empty: for signed values the midpoint (= 0)
                    for (int i = 0; i < 16; ++i) {
                        block[std::size_t(i)] = {std::uint8_t(l.codec == Codec::Bc5Signed ? 128 : 0),
                                                 ch2[std::size_t(i)], ch1[std::size_t(i)], 255};
                    }
                    break;
                case Codec::Bc7:
                    bcn::decodeBc7(src, block);
                    break;
                default:
                    break;
                }
                for (int y = 0; y < 4 && by * 4 + y < h; ++y) {
                    for (int x = 0; x < 4 && bx * 4 + x < w; ++x) {
                        out[std::size_t(by * 4 + y) * std::size_t(w) + std::size_t(bx * 4 + x)] =
                            block[std::size_t(y * 4 + x)];
                    }
                }
            }
        }
        return out;
    }
    const int bpp = l.bits / 8;
    for (std::size_t i = 0; i < out.size(); ++i, src += bpp) {
        std::uint32_t p = 0;
        for (int b = 0; b < bpp; ++b) {
            p |= std::uint32_t(src[b]) << (8 * b);
        }
        core::ColorBgra c{0, 0, 0, 255};
        switch (l.codec) {
        case Codec::Masks:
            c.r = maskValue(p, l.masks[0]);
            c.g = maskValue(p, l.masks[1]);
            c.b = maskValue(p, l.masks[2]);
            c.a = l.masks[3] ? maskValue(p, l.masks[3]) : 255;
            break;
        case Codec::Luminance:
            c.r = c.g = c.b = maskValue(p, l.masks[0] ? l.masks[0] : 0xFF);
            c.a = l.masks[3] ? maskValue(p, l.masks[3]) : 255;
            break;
        case Codec::LumAlpha:
            c.r = c.g = c.b = std::uint8_t(p & 0xFF);
            c.a = std::uint8_t(p >> 8);
            break;
        case Codec::Alpha8:
            c = {0, 0, 0, std::uint8_t(p & 0xFF)};
            break;
        case Codec::DuDv:
            c.r = std::uint8_t(std::int8_t(p & 0xFF) + 128);
            c.g = std::uint8_t(std::int8_t((p >> 8) & 0xFF) + 128);
            c.b = 128;
            break;
        case Codec::R32F: {
            float f = 0;
            std::memcpy(&f, &p, 4);
            const std::uint8_t v = std::uint8_t(std::clamp(int(std::lround(f * 255.0f)), 0, 255));
            c.r = c.g = c.b = v;
            break;
        }
        default:
            break;
        }
        out[i] = c;
    }
    return out;
}

Layout layoutFromDxgi(std::uint32_t dxgi) {
    switch (dxgi) {
    case Bc1Unorm:
    case Bc1Srgb:
        return {Codec::Bc1};
    case Bc2Unorm:
    case Bc2Srgb:
        return {Codec::Bc2};
    case Bc3Unorm:
    case Bc3Srgb:
        return {Codec::Bc3};
    case Bc4Unorm:
        return {Codec::Bc4};
    case Bc4Snorm:
        return {Codec::Bc4Signed};
    case Bc5Unorm:
        return {Codec::Bc5};
    case Bc5Snorm:
        return {Codec::Bc5Signed};
    case Bc6hUf16:
    case Bc6hSf16:
        return {Codec::Bc6h};
    case Bc7Unorm:
    case Bc7Srgb:
        return {Codec::Bc7};
    case R8G8B8A8Unorm:
    case R8G8B8A8Srgb:
        return {Codec::Masks, 32, {0x000000FF, 0x0000FF00, 0x00FF0000, 0xFF000000}};
    case B8G8R8A8Unorm:
    case B8G8R8A8Srgb:
        return {Codec::Masks, 32, {0x00FF0000, 0x0000FF00, 0x000000FF, 0xFF000000}};
    case B8G8R8X8Unorm:
    case B8G8R8X8Srgb:
        return {Codec::Masks, 32, {0x00FF0000, 0x0000FF00, 0x000000FF, 0}};
    case B5G6R5:
        return {Codec::Masks, 16, {0xF800, 0x07E0, 0x001F, 0}};
    case B5G5R5A1:
        return {Codec::Masks, 16, {0x7C00, 0x03E0, 0x001F, 0x8000}};
    case B4G4R4A4:
        return {Codec::Masks, 16, {0x0F00, 0x00F0, 0x000F, 0xF000}};
    case R8Unorm:
        return {Codec::Luminance, 8, {0xFF, 0, 0, 0}};
    case A8Unorm:
        return {Codec::Alpha8, 8};
    case R8G8Unorm:
        return {Codec::Masks, 16, {0x00FF, 0xFF00, 0, 0}};
    case R8G8Snorm:
        return {Codec::DuDv, 16};
    case R32Float:
        return {Codec::R32F, 32};
    default:
        throw FormatError("This DDS format (DXGI " + std::to_string(dxgi) + ") is not supported.");
    }
}

// --- Writing --------------------------------------------------------------------------------

void putU32(Bytes& out, std::uint32_t v) {
    for (int i = 0; i < 4; ++i) {
        out.push_back(std::uint8_t(v >> (8 * i)));
    }
}

/// Reduce a channel to `levels` levels with error diffusion (for 16-bit formats).
void ditherToLevels(core::ImageBuffer& img, const int levels[4]) {
    const int w = img.width();
    std::vector<float> cur(std::size_t(w + 2) * 4, 0.0f), next(std::size_t(w + 2) * 4, 0.0f);
    for (int y = 0; y < img.height(); ++y) {
        std::fill(next.begin(), next.end(), 0.0f);
        for (int x = 0; x < w; ++x) {
            core::ColorBgra& c = img.at(x, y);
            std::uint8_t* ch[4] = {&c.r, &c.g, &c.b, &c.a};
            for (int k = 0; k < 4; ++k) {
                if (levels[k] <= 1 || levels[k] >= 256) {
                    continue;
                }
                const float v = std::clamp(*ch[k] + cur[std::size_t(x + 1) * 4 + std::size_t(k)], 0.0f, 255.0f);
                const float step = 255.0f / float(levels[k] - 1);
                const float q = std::round(v / step) * step;
                *ch[k] = std::uint8_t(std::clamp(int(std::lround(q)), 0, 255));
                const float e = v - q;
                cur[std::size_t(x + 2) * 4 + std::size_t(k)] += e * 7 / 16;
                next[std::size_t(x) * 4 + std::size_t(k)] += e * 3 / 16;
                next[std::size_t(x + 1) * 4 + std::size_t(k)] += e * 5 / 16;
                next[std::size_t(x + 2) * 4 + std::size_t(k)] += e * 1 / 16;
            }
        }
        std::swap(cur, next);
    }
}

std::uint32_t packMasks(const core::ColorBgra& c, const std::uint32_t masks[4]) {
    std::uint32_t p = 0;
    const std::uint8_t v[4] = {c.r, c.g, c.b, c.a};
    for (int k = 0; k < 4; ++k) {
        if (masks[k] == 0) {
            continue;
        }
        const int shift = std::countr_zero(masks[k]);
        const std::uint32_t max = masks[k] >> shift;
        p |= ((std::uint32_t(v[k]) * max + 127) / 255) << shift;
    }
    return p;
}

std::uint8_t luma(const core::ColorBgra& c) {
    return std::uint8_t(std::clamp(int(std::lround(0.299 * c.r + 0.587 * c.g + 0.114 * c.b)), 0, 255));
}

void encodeSurface(Bytes& out, core::ImageBuffer img, const Layout& l, const bcn::EncodeOptions& o) {
    const int w = img.width(), h = img.height();
    if (isBlockCodec(l.codec)) {
        if (l.codec == Codec::Bc6h) {
            throw FormatError("BC6H is not supported yet. Please choose another format.");
        }
        const int bytes = blockBytes(l.codec);
        std::uint8_t dst[16];
        for (int by = 0; by < (h + 3) / 4; ++by) {
            for (int bx = 0; bx < (w + 3) / 4; ++bx) {
                bcn::Block block;
                for (int y = 0; y < 4; ++y) {
                    for (int x = 0; x < 4; ++x) {
                        // pad edge blocks with the last pixel
                        block[std::size_t(y * 4 + x)] = img.at(std::min(bx * 4 + x, w - 1), std::min(by * 4 + y, h - 1));
                    }
                }
                bcn::Channel a, b;
                switch (l.codec) {
                case Codec::Bc1:
                    bcn::encodeBc1(block, dst, o, true);
                    break;
                case Codec::Bc2:
                    bcn::encodeBc2(block, dst, o);
                    break;
                case Codec::Bc3:
                    bcn::encodeBc3(block, dst, o);
                    break;
                case Codec::Bc3Rxgb:
                    for (auto& c : block) {
                        c.a = c.r;
                        c.r = 0;
                    }
                    bcn::encodeBc3(block, dst, o);
                    break;
                case Codec::Bc4:
                case Codec::Bc4Signed:
                    for (int i = 0; i < 16; ++i) {
                        a[std::size_t(i)] = block[std::size_t(i)].r;
                    }
                    bcn::encodeBc4(a, dst, l.codec == Codec::Bc4Signed);
                    break;
                case Codec::Bc5:
                case Codec::Bc5Signed:
                    for (int i = 0; i < 16; ++i) {
                        a[std::size_t(i)] = block[std::size_t(i)].r;
                        b[std::size_t(i)] = block[std::size_t(i)].g;
                    }
                    bcn::encodeBc4(a, dst, l.codec == Codec::Bc5Signed);
                    bcn::encodeBc4(b, dst + 8, l.codec == Codec::Bc5Signed);
                    break;
                case Codec::Bc7:
                    bcn::encodeBc7(block, dst, o);
                    break;
                default:
                    break;
                }
                out.insert(out.end(), dst, dst + bytes);
            }
        }
        return;
    }
    if (o.dither && l.codec == Codec::Masks && l.bits == 16) {
        int levels[4];
        for (int k = 0; k < 4; ++k) {
            levels[k] = l.masks[k] ? int(l.masks[k] >> std::countr_zero(l.masks[k])) + 1 : 256;
        }
        ditherToLevels(img, levels);
    }
    const int bpp = l.bits / 8;
    for (const core::ColorBgra& c : img.pixels) {
        std::uint32_t p = 0;
        switch (l.codec) {
        case Codec::Masks:
            p = packMasks(c, l.masks);
            break;
        case Codec::Luminance:
            p = luma(c);
            break;
        case Codec::LumAlpha:
            p = std::uint32_t(luma(c)) | (std::uint32_t(c.a) << 8);
            break;
        case Codec::DuDv:
            p = std::uint32_t(std::uint8_t(int(c.r) - 128)) | (std::uint32_t(std::uint8_t(int(c.g) - 128)) << 8);
            break;
        case Codec::R32F: {
            const float f = float(luma(c)) / 255.0f;
            std::memcpy(&p, &f, 4);
            break;
        }
        default:
            break;
        }
        for (int b = 0; b < bpp; ++b) {
            out.push_back(std::uint8_t(p >> (8 * b)));
        }
    }
}

/// Six faces from a horizontal (4:3) or vertical (3:4) cross ⚠︎ (the usual layout:
/// +Y top, −X +Z +X (−Z) in the middle, −Y bottom; for the vertical cross −Z at the bottom, rotated).
std::vector<core::ImageBuffer> facesFromCross(const core::ImageBuffer& img) {
    const int w = img.width(), h = img.height();
    int s = 0;
    struct Cell {
        int col, row;
        bool rotate;
    };
    std::array<Cell, 6> cells{};
    if (w * 3 == h * 4) {
        s = w / 4;
        cells = {{{2, 1, false}, {0, 1, false}, {1, 0, false}, {1, 2, false}, {1, 1, false}, {3, 1, false}}};
    } else if (w * 4 == h * 3) {
        s = w / 3;
        cells = {{{2, 1, false}, {0, 1, false}, {1, 0, false}, {1, 2, false}, {1, 1, false}, {1, 3, true}}};
    } else {
        throw FormatError("For a cube map the image must be a cross with an aspect ratio of 4:3 or 3:4.");
    }
    std::vector<core::ImageBuffer> faces;
    for (const Cell& c : cells) {
        core::ImageBuffer f({s, s});
        for (int y = 0; y < s; ++y) {
            for (int x = 0; x < s; ++x) {
                const int sx = c.rotate ? s - 1 - x : x;
                const int sy = c.rotate ? s - 1 - y : y;
                f.at(x, y) = img.at(c.col * s + sx, c.row * s + sy);
            }
        }
        faces.push_back(std::move(f));
    }
    return faces;
}

core::ImageBuffer crossFromFaces(const std::vector<std::vector<core::ColorBgra>>& faces, int s) {
    core::ImageBuffer img({s * 4, s * 3});
    static constexpr int kCol[6] = {2, 0, 1, 1, 1, 3};
    static constexpr int kRow[6] = {1, 1, 0, 2, 1, 1};
    for (int f = 0; f < 6; ++f) {
        for (int y = 0; y < s; ++y) {
            for (int x = 0; x < s; ++x) {
                img.at(kCol[f] * s + x, kRow[f] * s + y) = faces[std::size_t(f)][std::size_t(y) * std::size_t(s) + std::size_t(x)];
            }
        }
    }
    return img;
}

class DdsFileType final : public FileType {
public:
    FileTypeInfo info() const override {
        return {"dds", "DirectDraw Surface (DDS)", {"dds"}, {"image/vnd-ms.dds", "image/x-dds"}, false, true};
    }

    bool matchesSignature(ByteSpan head) const override { return head.size() >= 4 && std::memcmp(head.data(), "DDS ", 4) == 0; }

    PropertySchema saveOptions() const override {
        std::vector<std::string> labels;
        for (const SaveFormat& f : saveFormats()) {
            labels.emplace_back(f.label);
        }
        // Options enabled per format (observed in the original ⚠︎)
        std::vector<int> ditherFormats, metricFormats;
        for (int i = 0; i <= 11; ++i) {
            ditherFormats.push_back(i);
        }
        for (int i : {13, 14, 22, 23, 24}) {
            ditherFormats.push_back(i);
        }
        for (int i = 0; i <= 6; ++i) {
            metricFormats.push_back(i);
        }
        metricFormats.push_back(13);
        metricFormats.push_back(14);
        std::vector<std::string> resampling;
        for (int i = 0; i < core::kResamplingModeCount; ++i) {
            resampling.emplace_back(core::resamplingModeName(core::ResamplingMode(i)));
        }
        return {Property::choice("format", "", labels, kDefaultFormat),
                Property::flag("dither", "Error diffusion dithering", true).enabledFor("format", ditherFormats),
                Property::choice("speed", "BC6H / BC7 compression speed", {"Fast", "Medium", "Slow"}, 1)
                    .enabledFor("format", {12, 13, 14}),
                Property::choice("metric", "Error metric", {"Perceptual", "Uniform"}, 0).enabledFor("format", metricFormats),
                Property::flag("cubemap", "Cube map from crossed image", false),
                Property::flag("mipmaps", "Generate mip maps", false),
                Property::choice("resampling", "", resampling, 0).enabledWhen("mipmaps"),
                Property::flag("gamma", "Use gamma correction", true).enabledWhen("mipmaps")};
    }

    std::unique_ptr<core::Document> load(ByteSpan data) const override {
        Reader r(data);
        if (r.u32(0) != kMagic || r.u32(4) != 124) {
            throw FormatError("The DDS file is damaged (header).");
        }
        const int h = int(r.u32(12));
        const int w = int(r.u32(16));
        checkImageSize(w, h);
        const std::uint32_t pfFlags = r.u32(80);
        const std::uint32_t fourcc = r.u32(84);
        const std::uint32_t bitCount = r.u32(88);
        const std::uint32_t masks[4] = {r.u32(92), r.u32(96), r.u32(100), r.u32(104)};
        const std::uint32_t caps2 = r.u32(112);
        std::size_t offset = 128;
        Layout layout;
        if ((pfFlags & kPfFourCc) && fourcc == fourCc("DX10")) {
            layout = layoutFromDxgi(r.u32(128));
            offset += 20;
        } else if (pfFlags & kPfFourCc) {
            if (fourcc == fourCc("DXT1")) {
                layout = {Codec::Bc1};
            } else if (fourcc == fourCc("DXT2") || fourcc == fourCc("DXT3")) {
                layout = {Codec::Bc2};
            } else if (fourcc == fourCc("DXT4") || fourcc == fourCc("DXT5")) {
                layout = {Codec::Bc3};
            } else if (fourcc == fourCc("RXGB")) {
                layout = {Codec::Bc3Rxgb};
            } else if (fourcc == fourCc("ATI1") || fourcc == fourCc("BC4U")) {
                layout = {Codec::Bc4};
            } else if (fourcc == fourCc("BC4S")) {
                layout = {Codec::Bc4Signed};
            } else if (fourcc == fourCc("ATI2") || fourcc == fourCc("BC5U")) {
                layout = {Codec::Bc5};
            } else if (fourcc == fourCc("BC5S")) {
                layout = {Codec::Bc5Signed};
            } else if (fourcc == 114) {
                layout = {Codec::R32F, 32};
            } else {
                throw FormatError("This DDS format is not supported.");
            }
        } else if (pfFlags & kPfBumpDuDv) {
            layout = {Codec::DuDv, int(bitCount)};
            if (bitCount != 16) {
                throw FormatError("This DDS format is not supported.");
            }
        } else if (pfFlags & kPfLuminance) {
            layout = {(pfFlags & kPfAlphaPixels) && bitCount == 16 && masks[0] == 0xFF ? Codec::LumAlpha : Codec::Luminance,
                      int(bitCount), {masks[0], 0, 0, (pfFlags & kPfAlphaPixels) ? masks[3] : 0}};
        } else if ((pfFlags & kPfAlpha) && !(pfFlags & kPfRgb)) {
            layout = {Codec::Alpha8, int(bitCount)};
        } else if (pfFlags & kPfRgb) {
            layout = {Codec::Masks, int(bitCount), {masks[0], masks[1], masks[2], (pfFlags & kPfAlphaPixels) ? masks[3] : 0}};
        } else {
            throw FormatError("This DDS format is not supported.");
        }
        if (!isBlockCodec(layout.codec) && layout.bits != 8 && layout.bits != 16 && layout.bits != 24 && layout.bits != 32) {
            throw FormatError("This DDS bit depth is not supported.");
        }
        // Skip the mip levels of the first surface to find the other faces of cube maps
        const std::uint32_t mipCount = std::max<std::uint32_t>(1, r.u32(28));
        auto chainBytes = [&]() {
            std::size_t total = 0;
            int mw = w, mh = h;
            for (std::uint32_t m = 0; m < mipCount; ++m) {
                total += surfaceBytes(layout, mw, mh);
                mw = std::max(1, mw / 2);
                mh = std::max(1, mh / 2);
            }
            return total;
        };
        if ((caps2 & kCaps2Cubemap) && (caps2 & kCaps2AllFaces) == kCaps2AllFaces && w == h) {
            std::vector<std::vector<core::ColorBgra>> faces;
            const std::size_t stride = chainBytes();
            for (int f = 0; f < 6; ++f) {
                faces.push_back(decodeSurface(r, offset + std::size_t(f) * stride, layout, w, h));
            }
            const core::ImageBuffer cross = crossFromFaces(faces, w);
            return documentFromPixels(cross.size, cross.pixels.data(), 96, 96);
        }
        const std::vector<core::ColorBgra> pixels = decodeSurface(r, offset, layout, w, h);
        return documentFromPixels({w, h}, pixels.data(), 96, 96);
    }

    Bytes save(const core::Document& document, const PropertyValues& options) const override {
        const PropertyValues v = resolvedOptions(options);
        const auto& formats = saveFormats();
        const SaveFormat& format = formats[std::size_t(std::clamp(v.choice("format"), 0, int(formats.size()) - 1))];
        const Layout& l = format.layout;
        bcn::EncodeOptions eo;
        eo.perceptual = v.choice("metric") == 0;
        eo.dither = v.flag("dither");
        eo.effort = v.choice("speed");

        core::ImageBuffer image(document.size());
        image.pixels = core::flatten(document);
        std::vector<core::ImageBuffer> faces;
        const bool cube = v.flag("cubemap");
        if (cube) {
            faces = facesFromCross(image);
        } else {
            faces.push_back(std::move(image));
        }
        const int w = faces.front().width(), h = faces.front().height();
        int mipCount = 1;
        if (v.flag("mipmaps")) {
            while ((std::max(w, h) >> (mipCount - 1)) > 1) {
                ++mipCount;
            }
        }
        const auto mode = core::ResamplingMode(std::clamp(v.choice("resampling"), 0, core::kResamplingModeCount - 1));

        Bytes out;
        putU32(out, kMagic);
        putU32(out, 124);
        std::uint32_t flags = kDdsdCaps | kDdsdHeight | kDdsdWidth | kDdsdPixelFormat;
        flags |= isBlockCodec(l.codec) ? kDdsdLinearSize : kDdsdPitch;
        if (mipCount > 1) {
            flags |= kDdsdMipMapCount;
        }
        putU32(out, flags);
        putU32(out, std::uint32_t(h));
        putU32(out, std::uint32_t(w));
        putU32(out, isBlockCodec(l.codec) ? std::uint32_t(surfaceBytes(l, w, h)) : std::uint32_t(w * (l.bits / 8)));
        putU32(out, 0);
        putU32(out, std::uint32_t(mipCount));
        for (int i = 0; i < 11; ++i) {
            putU32(out, 0);
        }
        // pixel format
        putU32(out, 32);
        const bool dx10 = format.dxgi != 0;
        if (dx10) {
            putU32(out, kPfFourCc);
            putU32(out, fourCc("DX10"));
            for (int i = 0; i < 5; ++i) {
                putU32(out, 0);
            }
        } else if (format.fourcc != 0) {
            putU32(out, kPfFourCc);
            putU32(out, format.fourcc);
            for (int i = 0; i < 5; ++i) {
                putU32(out, 0);
            }
        } else {
            std::uint32_t pf = 0;
            std::uint32_t m[4] = {l.masks[0], l.masks[1], l.masks[2], l.masks[3]};
            switch (l.codec) {
            case Codec::Luminance:
                pf = kPfLuminance;
                m[0] = 0xFF;
                break;
            case Codec::LumAlpha:
                pf = kPfLuminance | kPfAlphaPixels;
                m[0] = 0xFF;
                m[3] = 0xFF00;
                break;
            case Codec::DuDv:
                pf = kPfBumpDuDv;
                m[0] = 0xFF;
                m[1] = 0xFF00;
                break;
            default:
                pf = kPfRgb | (m[3] ? kPfAlphaPixels : 0);
                break;
            }
            putU32(out, pf);
            putU32(out, 0);
            putU32(out, std::uint32_t(l.bits));
            for (std::uint32_t mask : m) {
                putU32(out, mask);
            }
        }
        std::uint32_t caps = kCapsTexture;
        if (mipCount > 1) {
            caps |= kCapsMipMap | kCapsComplex;
        }
        if (cube) {
            caps |= kCapsComplex;
        }
        putU32(out, caps);
        putU32(out, cube ? kCaps2Cubemap | kCaps2AllFaces : 0);
        putU32(out, 0);
        putU32(out, 0);
        putU32(out, 0);
        if (dx10) {
            putU32(out, format.dxgi);
            putU32(out, 3); // TEXTURE2D
            putU32(out, cube ? 0x4 : 0);
            putU32(out, 1);
            putU32(out, 0);
        }
        for (const core::ImageBuffer& face : faces) {
            core::ImageBuffer level = face;
            for (int m = 0; m < mipCount; ++m) {
                if (m > 0) {
                    const core::Size next{std::max(1, w >> m), std::max(1, h >> m)};
                    level = core::resample(face, next, mode, v.flag("gamma"));
                }
                encodeSurface(out, level, l, eo);
            }
        }
        return out;
    }
};

} // namespace

std::unique_ptr<FileType> createDdsFileType() { return std::make_unique<DdsFileType>(); }

} // namespace zen::io
