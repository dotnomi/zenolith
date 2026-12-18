// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// Shared pixel helpers of the adjustments and effects.

#include <zen/core/ColorBgra.h>
#include <zen/core/Transform.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <vector>

namespace zen::effects {

[[nodiscard]] inline std::uint8_t clamp8(double v) {
    return static_cast<std::uint8_t>(std::clamp(std::lround(v), 0L, 255L));
}
[[nodiscard]] inline std::uint8_t clamp8i(int v) { return static_cast<std::uint8_t>(std::clamp(v, 0, 255)); }

/// Brightness according to BT.601 (0 … 255).
[[nodiscard]] inline int luma(core::ColorBgra c) { return (c.r * 19595 + c.g * 38470 + c.b * 7471 + 32768) >> 16; }

/// Table 0 … 255 → 0 … 255, for channel adjustments.
using Lut = std::array<std::uint8_t, 256>;
template <typename Fn>
[[nodiscard]] Lut makeLut(Fn&& fn) {
    Lut lut{};
    for (int i = 0; i < 256; ++i) {
        lut[std::size_t(i)] = clamp8(fn(double(i)));
    }
    return lut;
}

/// Curve through control points (x0, y0, x1, y1, …; 0 … 255), monotone cubic interpolation.
[[nodiscard]] Lut curveLut(const std::vector<double>& xy);

struct Hsv {
    double h = 0; ///< 0 … 360
    double s = 0; ///< 0 … 1
    double v = 0; ///< 0 … 1
};
[[nodiscard]] Hsv toHsv(core::ColorBgra c);
[[nodiscard]] core::ColorBgra fromHsv(Hsv hsv, std::uint8_t alpha);

/// sRGB ↔ linear (tables).
[[nodiscard]] double srgbToLinear(std::uint8_t v);
[[nodiscard]] std::uint8_t linearToSrgb(double v);

/// Normalized 1-D Gaussian kernel with radius ⌈3σ⌉.
[[nodiscard]] std::vector<float> gaussianKernel(double radius);

/// Pixel with coordinates clamped to the edge.
[[nodiscard]] inline core::ColorBgra clampedAt(const core::ImageBuffer& img, int x, int y) {
    return img.at(std::clamp(x, 0, img.width() - 1), std::clamp(y, 0, img.height() - 1));
}

/// Premultiplied accumulation buffer for weighted averages (handles transparency correctly).
struct Accum {
    double b = 0, g = 0, r = 0, a = 0, w = 0;
    void add(core::ColorBgra c, double weight) {
        const double wa = weight * c.a;
        b += c.b * wa;
        g += c.g * wa;
        r += c.r * wa;
        a += wa;
        w += weight;
    }
    [[nodiscard]] core::ColorBgra result() const {
        if (a <= 0 || w <= 0) {
            return core::ColorBgra::transparent();
        }
        return {clamp8(b / a), clamp8(g / a), clamp8(r / a), clamp8(a / w)};
    }
};

/// Edge behavior of distorting effects (choice in the dialogs).
enum class EdgeBehavior : std::uint8_t { Clamp, Reflect, Wrap, Transparent, Primary, Secondary, Original };

/// Bilinear sampling with edge behavior; `fallback` for Primary/Secondary/Original.
[[nodiscard]] core::ColorBgra sampleEdge(const core::ImageBuffer& img, double x, double y, EdgeBehavior edge,
                                         core::ColorBgra fallback);

/// Deterministic randomness (xorshift) for reproducible effects.
class Random {
public:
    explicit Random(std::uint64_t seed) : m_state(seed * 0x9E3779B97F4A7C15ULL + 0x632BE59BD9B4E019ULL) {
        if (m_state == 0) {
            m_state = 1;
        }
    }
    std::uint64_t next() {
        m_state ^= m_state << 13;
        m_state ^= m_state >> 7;
        m_state ^= m_state << 17;
        return m_state;
    }
    double uniform() { return double(next() >> 11) * (1.0 / 9007199254740992.0); }
    int below(int n) { return int(next() % std::uint64_t(std::max(1, n))); }

private:
    std::uint64_t m_state;
};

/// Hash of two coordinates and a seed → 0 … 1 (for position-fixed randomness per pixel).
[[nodiscard]] inline double hashNoise(int x, int y, std::uint32_t seed) {
    std::uint64_t h = std::uint64_t(std::uint32_t(x)) * 0x9E3779B1ULL ^ std::uint64_t(std::uint32_t(y)) * 0x85EBCA77ULL ^
                      std::uint64_t(seed) * 0xC2B2AE3DULL;
    h ^= h >> 33;
    h *= 0xFF51AFD7ED558CCDULL;
    h ^= h >> 33;
    h *= 0xC4CEB9FE1A85EC53ULL;
    h ^= h >> 33;
    return double(h >> 11) * (1.0 / 9007199254740992.0);
}

} // namespace zen::effects
