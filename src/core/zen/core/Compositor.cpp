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
            blendNormal(dst + y * dstStride, layerBuffer.data() + static_cast<std::ptrdiff_t>(y) * rect.width,
                        rect.width, layer.opacity);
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
