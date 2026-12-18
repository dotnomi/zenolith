// SPDX-License-Identifier: GPL-3.0-or-later
#include <zen/core/Gradient.h>

#include <zen/core/SelectionOperations.h>

#include <algorithm>
#include <cmath>
#include <numbers>

namespace zen::core {

namespace {

constexpr double kTwoPi = 2.0 * std::numbers::pi;

double fraction(double v) { return v - std::floor(v); }

bool needsSupersampling(const GradientParams& p) {
    // Only where the gradient has discontinuities; otherwise supersampling changes nothing visible.
    return p.antialias && (p.repeat == GradientRepeat::Sawtooth || p.type == GradientType::SpiralClockwise ||
                           p.type == GradientType::SpiralCounterClockwise);
}

std::uint8_t truncByte(double v) { return static_cast<std::uint8_t>(std::clamp(v, 0.0, 255.0)); }

} // namespace

double gradientPosition(const GradientParams& p, double x, double y) {
    const double dx = p.end.x - p.start.x;
    const double dy = p.end.y - p.start.y;
    const double len2 = std::max(dx * dx + dy * dy, 1e-12);
    const double px = x - p.start.x;
    const double py = y - p.start.y;
    const double u = (px * dx + py * dy) / len2; // along the direction, 1 = end point
    const double v = (py * dx - px * dy) / len2; // across it, in the same unit
    switch (p.type) {
    case GradientType::Linear:
        return u;
    case GradientType::LinearReflected:
        return std::abs(u);
    case GradientType::Diamond:
        return std::abs(u) + std::abs(v);
    case GradientType::Radial:
        return std::hypot(u, v);
    case GradientType::Conical:
        return std::abs(std::atan2(v, u)) / std::numbers::pi;
    case GradientType::SpiralClockwise:
        return fraction(std::atan2(v, u) / kTwoPi + std::hypot(u, v));
    case GradientType::SpiralCounterClockwise:
        return fraction(-std::atan2(v, u) / kTwoPi + std::hypot(u, v));
    }
    return u;
}

double applyGradientRepeat(GradientRepeat repeat, double t) {
    switch (repeat) {
    case GradientRepeat::Sawtooth:
        return fraction(t);
    case GradientRepeat::Triangle: {
        const double m = t - 2.0 * std::floor(t / 2.0);
        return m <= 1.0 ? m : 2.0 - m;
    }
    case GradientRepeat::None:
        break;
    }
    return std::clamp(t, 0.0, 1.0);
}

ColorBgra gradientColor(ColorBgra a, ColorBgra b, double t) {
    t = std::clamp(t, 0.0, 1.0);
    if (a.a == b.a) { // most common case: same opacity, interpolate directly
        return {truncByte(a.b + (b.b - a.b) * t), truncByte(a.g + (b.g - a.g) * t), truncByte(a.r + (b.r - a.r) * t),
                a.a};
    }
    const double aa = a.a / 255.0;
    const double ba = b.a / 255.0;
    const double alpha = aa + (ba - aa) * t;
    if (alpha <= 0.0) {
        return ColorBgra::transparent();
    }
    auto ch = [&](std::uint8_t ca, std::uint8_t cb) { return truncByte((ca * aa + (cb * ba - ca * aa) * t) / alpha); };
    return {ch(a.b, b.b), ch(a.g, b.g), ch(a.r, b.r), truncByte(alpha * 255.0 + 0.5)};
}

Rect renderGradient(Document& document, int layerIndex, const std::vector<TilePtr>& before,
                    const GradientParams& p) {
    TiledSurface& surface = document.layer(layerIndex).surface;
    for (int i = 0; i < surface.tileCount(); ++i) {
        if (surface.tileAt(i) != before[std::size_t(i)]) {
            surface.setTileAt(i, before[std::size_t(i)]);
        }
    }
    const Selection& selection = document.selection();
    const Rect area = selection.isEmpty() ? document.bounds() : selection.bounds().intersected(document.bounds());
    if (area.isEmpty()) {
        return {};
    }
    const bool supersample = needsSupersampling(p);
    static constexpr double kOffsets[2] = {-0.25, 0.25};
    const double startAlpha = p.startColor.a;
    const double endAlpha = 255.0 - p.endColor.a; // transparency mode: the end point becomes transparent

    std::vector<ColorBgra> row(std::size_t(area.width));
    forEachEditableSpan(selection, area, [&](int y, int x0, int x1) {
        const int n = x1 - x0;
        surface.readRect({x0, y, n, 1}, row.data(), n);
        for (int i = 0; i < n; ++i) {
            const int x = x0 + i;
            ColorBgra& dst = row[std::size_t(i)];
            if (p.alphaOnly) {
                double factor = 0;
                if (supersample) {
                    for (double oy : kOffsets) {
                        for (double ox : kOffsets) {
                            const double t = applyGradientRepeat(p.repeat, gradientPosition(p, x + ox, y + oy));
                            factor += (startAlpha + (endAlpha - startAlpha) * t) / 4.0;
                        }
                    }
                } else {
                    const double t = applyGradientRepeat(p.repeat, gradientPosition(p, x, y));
                    factor = startAlpha + (endAlpha - startAlpha) * t;
                }
                dst.a = static_cast<std::uint8_t>((dst.a * factor) / 255.0 + 0.5);
                continue;
            }
            ColorBgra color;
            if (supersample) {
                double b = 0, g = 0, r = 0, a = 0;
                for (double oy : kOffsets) {
                    for (double ox : kOffsets) {
                        const ColorBgra c = gradientColor(
                            p.startColor, p.endColor, applyGradientRepeat(p.repeat, gradientPosition(p, x + ox, y + oy)));
                        b += c.b * c.a;
                        g += c.g * c.a;
                        r += c.r * c.a;
                        a += c.a;
                    }
                }
                color = a > 0 ? ColorBgra{truncByte(b / a + 0.5), truncByte(g / a + 0.5), truncByte(r / a + 0.5),
                                          truncByte(a / 4.0 + 0.5)}
                              : ColorBgra::transparent();
            } else {
                color = gradientColor(p.startColor, p.endColor, applyGradientRepeat(p.repeat, gradientPosition(p, x, y)));
            }
            dst = applyPaint(dst, color, 255, p.blend, p.blendMode);
        }
        surface.writeRect({x0, y, n, 1}, row.data(), n);
    });
    return area;
}

} // namespace zen::core
