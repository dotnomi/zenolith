// SPDX-License-Identifier: GPL-3.0-or-later
#include <zen/effects/PixelMath.h>

namespace zen::effects {

Hsv toHsv(core::ColorBgra c) {
    const double r = c.r / 255.0;
    const double g = c.g / 255.0;
    const double b = c.b / 255.0;
    const double mx = std::max({r, g, b});
    const double mn = std::min({r, g, b});
    const double d = mx - mn;
    Hsv out;
    out.v = mx;
    out.s = mx <= 0 ? 0 : d / mx;
    if (d <= 0) {
        out.h = 0;
    } else if (mx == r) {
        out.h = 60 * std::fmod((g - b) / d + 6, 6.0);
    } else if (mx == g) {
        out.h = 60 * ((b - r) / d + 2);
    } else {
        out.h = 60 * ((r - g) / d + 4);
    }
    return out;
}

core::ColorBgra fromHsv(Hsv hsv, std::uint8_t alpha) {
    const double h = std::fmod(std::fmod(hsv.h, 360.0) + 360.0, 360.0) / 60.0;
    const double s = std::clamp(hsv.s, 0.0, 1.0);
    const double v = std::clamp(hsv.v, 0.0, 1.0);
    const double c = v * s;
    const double x = c * (1 - std::abs(std::fmod(h, 2.0) - 1));
    const double m = v - c;
    double r = 0, g = 0, b = 0;
    switch (int(h)) {
    case 0: r = c; g = x; break;
    case 1: r = x; g = c; break;
    case 2: g = c; b = x; break;
    case 3: g = x; b = c; break;
    case 4: r = x; b = c; break;
    default: r = c; b = x; break;
    }
    return {clamp8((b + m) * 255), clamp8((g + m) * 255), clamp8((r + m) * 255), alpha};
}

double srgbToLinear(std::uint8_t v) {
    static const std::array<double, 256> table = [] {
        std::array<double, 256> t{};
        for (int i = 0; i < 256; ++i) {
            const double c = i / 255.0;
            t[std::size_t(i)] = c <= 0.04045 ? c / 12.92 : std::pow((c + 0.055) / 1.055, 2.4);
        }
        return t;
    }();
    return table[v];
}

std::uint8_t linearToSrgb(double v) {
    v = std::clamp(v, 0.0, 1.0);
    const double c = v <= 0.0031308 ? v * 12.92 : 1.055 * std::pow(v, 1 / 2.4) - 0.055;
    return clamp8(c * 255);
}

std::vector<float> gaussianKernel(double radius) {
    // σ = radius/2 ⚠︎ (ratio to the original still to be matched via golden test)
    const double sigma = std::max(0.01, radius / 2.0);
    const int r = radius <= 0 ? 0 : std::max(1, int(std::ceil(3 * sigma)));
    std::vector<float> k(std::size_t(2 * r + 1));
    double sum = 0;
    for (int i = -r; i <= r; ++i) {
        const double w = std::exp(-(i * i) / (2 * sigma * sigma));
        k[std::size_t(i + r)] = float(w);
        sum += w;
    }
    for (float& w : k) {
        w = float(w / sum);
    }
    return k;
}

namespace {
int reflect(int v, int n) {
    if (n <= 1) {
        return 0;
    }
    const int period = 2 * n;
    v %= period;
    if (v < 0) {
        v += period;
    }
    return v < n ? v : period - 1 - v;
}
int wrap(int v, int n) { return ((v % n) + n) % n; }
} // namespace

core::ColorBgra sampleEdge(const core::ImageBuffer& img, double x, double y, EdgeBehavior edge,
                           core::ColorBgra fallback) {
    const int w = img.width();
    const int h = img.height();
    if (w <= 0 || h <= 0) {
        return fallback;
    }
    const bool outside = x < -0.5 || y < -0.5 || x > w - 0.5 || y > h - 0.5;
    if (outside) {
        switch (edge) {
        case EdgeBehavior::Transparent:
            return core::ColorBgra::transparent();
        case EdgeBehavior::Primary:
        case EdgeBehavior::Secondary:
        case EdgeBehavior::Original:
            return fallback;
        default:
            break;
        }
    }
    const double fx = x - 0.5 + 0.5;
    const double fy = y - 0.5 + 0.5;
    const int x0 = int(std::floor(fx - 0.5));
    const int y0 = int(std::floor(fy - 0.5));
    const double tx = fx - 0.5 - x0;
    const double ty = fy - 0.5 - y0;
    auto at = [&](int px, int py) {
        switch (edge) {
        case EdgeBehavior::Reflect:
            return img.at(reflect(px, w), reflect(py, h));
        case EdgeBehavior::Wrap:
            return img.at(wrap(px, w), wrap(py, h));
        default:
            return img.at(std::clamp(px, 0, w - 1), std::clamp(py, 0, h - 1));
        }
    };
    Accum acc;
    acc.add(at(x0, y0), (1 - tx) * (1 - ty));
    acc.add(at(x0 + 1, y0), tx * (1 - ty));
    acc.add(at(x0, y0 + 1), (1 - tx) * ty);
    acc.add(at(x0 + 1, y0 + 1), tx * ty);
    return acc.result();
}

} // namespace zen::effects
