// SPDX-License-Identifier: GPL-3.0-or-later
#include <zen/core/Compositor.h>

#include <algorithm>

namespace zen::core {

namespace {

constexpr int div255(int v) { return (v + 127) / 255; }

bool isPassThrough(const Document& document, int& onlyLayer) {
    onlyLayer = -1;
    for (int i = 0; i < document.layerCount(); ++i) {
        const Layer& layer = document.layer(i);
        if (!layer.visible || layer.opacity == 0) {
            continue;
        }
        if (onlyLayer != -1 || layer.opacity != 255 || layer.blendMode != BlendMode::Normal) {
            return false;
        }
        onlyLayer = i;
    }
    return true;
}

} // namespace

void blendNormal(ColorBgra* dst, const ColorBgra* src, int count, std::uint8_t opacity) {
    for (int i = 0; i < count; ++i) {
        const ColorBgra s = src[i];
        const int sa = div255(s.a * opacity);
        if (sa == 0) {
            continue;
        }
        ColorBgra& d = dst[i];
        if (sa == 255 || d.a == 0) {
            d = {s.b, s.g, s.r, static_cast<std::uint8_t>(sa)};
            continue;
        }
        const int inv = 255 - sa;
        const int da = d.a;
        const int outA = sa + div255(da * inv);
        const int den = outA * 255;
        auto mix = [&](int sc, int dc) {
            const int num = sc * sa * 255 + dc * da * inv;
            return static_cast<std::uint8_t>(std::min(255, (num + den / 2) / den));
        };
        d = {mix(s.b, d.b), mix(s.g, d.g), mix(s.r, d.r), static_cast<std::uint8_t>(outA)};
    }
}

int blendChannel(BlendMode mode, int b, int s) {
    switch (mode) {
    case BlendMode::Normal: return s;
    case BlendMode::Multiply: return div255(b * s);
    case BlendMode::Additive: return std::min(255, b + s);
    case BlendMode::ColorBurn:
        if (b == 255) {
            return 255;
        }
        return s == 0 ? 0 : std::max(0, 255 - ((255 - b) * 255 + s / 2) / s);
    case BlendMode::ColorDodge:
        if (b == 0) {
            return 0;
        }
        return s == 255 ? 255 : std::min(255, (b * 255 + (255 - s) / 2) / (255 - s));
    case BlendMode::Reflect: return s == 255 ? 255 : std::min(255, (b * b + (255 - s) / 2) / (255 - s));
    case BlendMode::Glow: return b == 255 ? 255 : std::min(255, (s * s + (255 - b) / 2) / (255 - b));
    case BlendMode::Overlay:
        return b < 128 ? div255(2 * b * s) : 255 - div255(2 * (255 - b) * (255 - s));
    case BlendMode::Difference: return std::abs(b - s);
    case BlendMode::Negation: return 255 - std::abs(255 - b - s);
    case BlendMode::Lighten: return std::max(b, s);
    case BlendMode::Darken: return std::min(b, s);
    case BlendMode::Screen: return 255 - div255((255 - b) * (255 - s));
    case BlendMode::Xor: return b ^ s;
    }
    return s;
}

void blendLayer(BlendMode mode, ColorBgra* dst, const ColorBgra* src, int count, std::uint8_t opacity) {
    if (mode == BlendMode::Normal) {
        blendNormal(dst, src, count, opacity);
        return;
    }
    for (int i = 0; i < count; ++i) {
        const ColorBgra s = src[i];
        const int sa = div255(s.a * opacity);
        if (sa == 0) {
            continue;
        }
        ColorBgra& d = dst[i];
        const int da = d.a;
        if (da == 0) {
            d = {s.b, s.g, s.r, static_cast<std::uint8_t>(sa)};
            continue;
        }
        // Co·ao = as·(1−ab)·Cs + as·ab·B(Cb, Cs) + (1−as)·ab·Cb
        // The sum of the three terms is scaled by 255², hence Co = sum / (ao·255).
        const int outA = sa + div255(da * (255 - sa));
        const long den = long(outA) * 255;
        auto mix = [&](int sc, int dc) {
            const long a1 = long(sa) * (255 - da) * sc;       // as·(1−ab)·Cs  ·255²
            const long a2 = long(sa) * da * blendChannel(mode, dc, sc); // as·ab·B  ·255²
            const long a3 = long(255 - sa) * da * dc;          // (1−as)·ab·Cb ·255²
            const long v = a1 + a2 + a3;
            return static_cast<std::uint8_t>(std::clamp((v + den / 2) / den, 0L, 255L));
        };
        d = {mix(s.b, d.b), mix(s.g, d.g), mix(s.r, d.r), static_cast<std::uint8_t>(outA)};
    }
}

void compositeRect(const Document& document, const Rect& rect, ColorBgra* dst, std::ptrdiff_t dstStride) {
    if (rect.isEmpty()) {
        return;
    }
    int onlyLayer = -1;
    if (isPassThrough(document, onlyLayer)) {
        if (onlyLayer >= 0) {
            document.layer(onlyLayer).surface.readRect(rect, dst, dstStride);
        } else {
            for (int y = 0; y < rect.height; ++y) {
                std::fill_n(dst + y * dstStride, rect.width, ColorBgra::transparent());
            }
        }
        return;
    }

    for (int y = 0; y < rect.height; ++y) {
        std::fill_n(dst + y * dstStride, rect.width, ColorBgra::transparent());
    }
    std::vector<ColorBgra> layerBuffer(static_cast<std::size_t>(rect.width) * static_cast<std::size_t>(rect.height));
    for (int i = 0; i < document.layerCount(); ++i) {
        const Layer& layer = document.layer(i);
        if (!layer.visible || layer.opacity == 0) {
            continue;
        }
        layer.surface.readRect(rect, layerBuffer.data(), rect.width);
        for (int y = 0; y < rect.height; ++y) {
            blendLayer(layer.blendMode, dst + y * dstStride,
                       layerBuffer.data() + static_cast<std::ptrdiff_t>(y) * rect.width, rect.width, layer.opacity);
        }
    }
}

std::vector<ColorBgra> flatten(const Document& document) {
    const Size size = document.size();
    std::vector<ColorBgra> pixels(static_cast<std::size_t>(size.width) * static_cast<std::size_t>(size.height));
    // Process in tile bands so the intermediate buffer stays small.
    for (int y = 0; y < size.height; y += kTileSize) {
        const Rect band{0, y, size.width, std::min(kTileSize, size.height - y)};
        compositeRect(document, band, pixels.data() + static_cast<std::ptrdiff_t>(y) * size.width, size.width);
    }
    return pixels;
}

} // namespace zen::core
