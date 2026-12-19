// SPDX-License-Identifier: GPL-3.0-or-later
#include <zen/core/Transform.h>

#include <zen/core/Compositor.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <optional>
#include <thread>

namespace zen::core {

// --- Affine -----------------------------------------------------------------------------------

Affine Affine::rotation(double radians) {
    const double cs = std::cos(radians);
    const double sn = std::sin(radians);
    return {cs, sn, -sn, cs, 0, 0};
}

Affine Affine::around(PointF pivot, const Affine& m) {
    return translation(pivot.x, pivot.y) * m * translation(-pivot.x, -pivot.y);
}

Affine Affine::inverted() const {
    const double det = determinant();
    if (std::abs(det) < 1e-12) {
        return {};
    }
    const double ia = d / det;
    const double ib = -b / det;
    const double ic = -c / det;
    const double id = a / det;
    return {ia, ib, ic, id, -(ia * tx + ic * ty), -(ib * tx + id * ty)};
}

bool Affine::isIntegerTranslation() const {
    return isTranslation() && tx == std::round(tx) && ty == std::round(ty);
}

Affine operator*(const Affine& l, const Affine& r) {
    return {l.a * r.a + l.c * r.b,
            l.b * r.a + l.d * r.b,
            l.a * r.c + l.c * r.d,
            l.b * r.c + l.d * r.d,
            l.a * r.tx + l.c * r.ty + l.tx,
            l.b * r.tx + l.d * r.ty + l.ty};
}

// --- Buffer -----------------------------------------------------------------------------------

ImageBuffer readSurface(const TiledSurface& surface, const Rect& rect) {
    ImageBuffer buffer(rect.size());
    const Rect inside = rect.intersected(surface.bounds());
    for (int y = inside.top(); y < inside.bottom(); ++y) {
        surface.readRect({inside.x, y, inside.width, 1}, buffer.row(y - rect.y) + (inside.x - rect.x), inside.width);
    }
    return buffer;
}

ImageBuffer readSurface(const TiledSurface& surface) { return readSurface(surface, surface.bounds()); }

TiledSurface surfaceFrom(const ImageBuffer& buffer) {
    TiledSurface surface(buffer.size);
    if (!buffer.size.isEmpty()) {
        surface.writeRect(Rect::fromSize(buffer.size), buffer.pixels.data(), buffer.width());
        surface.shareUniformTiles();
    }
    return surface;
}

TiledSurface remapSurface(const TiledSurface& src, Remap op) {
    const int w = src.width();
    const int h = src.height();
    const bool swap = op == Remap::Rotate90 || op == Remap::Rotate270;
    TiledSurface out(swap ? Size{h, w} : Size{w, h});
    // target pixel → source pixel
    auto map = [&](int x, int y) -> Point {
        switch (op) {
        case Remap::FlipHorizontal: return {w - 1 - x, y};
        case Remap::FlipVertical: return {x, h - 1 - y};
        case Remap::Rotate180: return {w - 1 - x, h - 1 - y};
        case Remap::Rotate90: return {y, h - 1 - x};
        case Remap::Rotate270: return {w - 1 - y, x};
        }
        return {x, y};
    };

    // Result per target tile: empty, single color (shared) or own data
    struct Result {
        std::shared_ptr<TileData> data;
        std::optional<ColorBgra> uniform;
    };
    const int count = out.tileCount();
    std::vector<Result> results(static_cast<std::size_t>(count));
    std::atomic<int> next{0};
    auto worker = [&] {
        std::vector<ColorBgra> buffer(std::size_t(kTileSize) * kTileSize);
        for (int index = next++; index < count; index = next++) {
            const Rect dst = out.tileRect(index);
            const Point a = map(dst.left(), dst.top());
            const Point b = map(dst.right() - 1, dst.bottom() - 1);
            const Rect srcRect{std::min(a.x, b.x), std::min(a.y, b.y), std::abs(a.x - b.x) + 1,
                               std::abs(a.y - b.y) + 1};
            bool empty = true;
            for (int sy = srcRect.top() / kTileSize; empty && sy <= (srcRect.bottom() - 1) / kTileSize; ++sy) {
                for (int sx = srcRect.left() / kTileSize; sx <= (srcRect.right() - 1) / kTileSize; ++sx) {
                    if (!src.isTileEmpty(sx, sy)) {
                        empty = false;
                        break;
                    }
                }
            }
            if (empty) {
                continue;
            }
            src.readRect(srcRect, buffer.data(), srcRect.width);
            const ColorBgra first = buffer[0];
            const std::size_t n = std::size_t(srcRect.width) * std::size_t(srcRect.height);
            if (std::all_of(buffer.begin(), buffer.begin() + std::ptrdiff_t(n), [&](ColorBgra c) { return c == first; })) {
                if (first != ColorBgra::transparent()) {
                    results[std::size_t(index)].uniform = first;
                }
                continue;
            }
            auto tile = std::make_shared<TileData>();
            for (int y = dst.top(); y < dst.bottom(); ++y) {
                ColorBgra* row = tile->row(y - dst.top());
                for (int x = dst.left(); x < dst.right(); ++x) {
                    const Point p = map(x, y);
                    row[x - dst.left()] = buffer[std::size_t(p.y - srcRect.top()) * std::size_t(srcRect.width) +
                                                 std::size_t(p.x - srcRect.left())];
                }
            }
            results[std::size_t(index)].data = std::move(tile);
        }
    };
    const int threads = std::clamp(int(std::thread::hardware_concurrency()), 1, std::max(1, count / 4));
    std::vector<std::thread> pool;
    for (int t = 1; t < threads; ++t) {
        pool.emplace_back(worker);
    }
    worker();
    for (std::thread& t : pool) {
        t.join();
    }

    std::vector<std::shared_ptr<TileData>> shared;
    for (int index = 0; index < count; ++index) {
        Result& r = results[std::size_t(index)];
        if (r.data) {
            out.setTileAt(index, std::move(r.data));
        } else if (r.uniform) {
            auto it = std::find_if(shared.begin(), shared.end(),
                                   [&](const std::shared_ptr<TileData>& t) { return t->row(0)[0] == *r.uniform; });
            if (it == shared.end()) {
                shared.push_back(std::make_shared<TileData>(*r.uniform));
                it = shared.end() - 1;
            }
            out.setTileAt(index, *it);
        }
    }
    return out;
}

// --- Sampling ---------------------------------------------------------------------------------

namespace {

/// sRGB transfer curve: 8 bit → linear (0 … 255) and back.
const std::array<double, 256>& srgbToLinearTable() {
    static const std::array<double, 256> table = [] {
        std::array<double, 256> t{};
        for (int i = 0; i < 256; ++i) {
            const double c = i / 255.0;
            t[std::size_t(i)] = 255.0 * (c <= 0.04045 ? c / 12.92 : std::pow((c + 0.055) / 1.055, 2.4));
        }
        return t;
    }();
    return table;
}

double linearToSrgb(double v) {
    const double c = std::clamp(v / 255.0, 0.0, 1.0);
    return 255.0 * (c <= 0.0031308 ? c * 12.92 : 1.055 * std::pow(c, 1.0 / 2.4) - 0.055);
}

struct Premul {
    double b = 0;
    double g = 0;
    double r = 0;
    double a = 0;
    bool linear = false;

    void add(ColorBgra c, double w) {
        const double wa = w * c.a;
        if (linear) {
            const auto& lin = srgbToLinearTable();
            b += lin[c.b] * wa;
            g += lin[c.g] * wa;
            r += lin[c.r] * wa;
        } else {
            b += c.b * wa;
            g += c.g * wa;
            r += c.r * wa;
        }
        a += wa;
    }

    [[nodiscard]] ColorBgra toColor() const {
        // Bicubic weights can become negative: clamp the opacity.
        const double alpha = std::clamp(a, 0.0, 255.0);
        if (alpha < 0.5) {
            return ColorBgra::transparent();
        }
        auto channel = [&](double v) {
            const double value = linear ? linearToSrgb(v / a) : v / a;
            return static_cast<std::uint8_t>(std::clamp(std::lround(value), 0L, 255L));
        };
        return {channel(b), channel(g), channel(r), static_cast<std::uint8_t>(std::lround(alpha))};
    }
};

ColorBgra pixelOrTransparent(const ImageBuffer& src, int x, int y) {
    if (x < 0 || y < 0 || x >= src.width() || y >= src.height()) {
        return ColorBgra::transparent();
    }
    return src.at(x, y);
}

/// Catmull-Rom (a = −0.5)
double cubicWeight(double t) {
    t = std::abs(t);
    constexpr double a = -0.5;
    if (t <= 1) {
        return (a + 2) * t * t * t - (a + 3) * t * t + 1;
    }
    if (t < 2) {
        return a * t * t * t - 5 * a * t * t + 8 * a * t - 4 * a;
    }
    return 0;
}

} // namespace

ColorBgra sample(const ImageBuffer& src, double x, double y, Interpolation mode, bool gammaCorrect) {
    switch (mode) {
    case Interpolation::NearestNeighbor:
        return pixelOrTransparent(src, int(std::floor(x)), int(std::floor(y)));
    case Interpolation::Bilinear: {
        const double u = x - 0.5;
        const double v = y - 0.5;
        const int x0 = int(std::floor(u));
        const int y0 = int(std::floor(v));
        const double fx = u - x0;
        const double fy = v - y0;
        Premul acc;
        acc.linear = gammaCorrect;
        acc.add(pixelOrTransparent(src, x0, y0), (1 - fx) * (1 - fy));
        acc.add(pixelOrTransparent(src, x0 + 1, y0), fx * (1 - fy));
        acc.add(pixelOrTransparent(src, x0, y0 + 1), (1 - fx) * fy);
        acc.add(pixelOrTransparent(src, x0 + 1, y0 + 1), fx * fy);
        return acc.toColor();
    }
    case Interpolation::Bicubic: {
        const double u = x - 0.5;
        const double v = y - 0.5;
        const int x0 = int(std::floor(u));
        const int y0 = int(std::floor(v));
        const double fx = u - x0;
        const double fy = v - y0;
        if (fx == 0 && fy == 0) {
            return pixelOrTransparent(src, x0, y0);
        }
        std::array<double, 4> wx{};
        std::array<double, 4> wy{};
        for (int i = 0; i < 4; ++i) {
            wx[std::size_t(i)] = cubicWeight(fx - (i - 1));
            wy[std::size_t(i)] = cubicWeight(fy - (i - 1));
        }
        Premul acc;
        acc.linear = gammaCorrect;
        for (int j = 0; j < 4; ++j) {
            for (int i = 0; i < 4; ++i) {
                acc.add(pixelOrTransparent(src, x0 + i - 1, y0 + j - 1), wx[std::size_t(i)] * wy[std::size_t(j)]);
            }
        }
        return acc.toColor();
    }
    }
    return ColorBgra::transparent();
}

Rect mappedBounds(const Rect& rect, const Affine& t) {
    if (rect.isEmpty()) {
        return {};
    }
    const std::array<PointF, 4> corners{PointF{double(rect.left()), double(rect.top())},
                                        PointF{double(rect.right()), double(rect.top())},
                                        PointF{double(rect.right()), double(rect.bottom())},
                                        PointF{double(rect.left()), double(rect.bottom())}};
    double minX = 1e18;
    double minY = 1e18;
    double maxX = -1e18;
    double maxY = -1e18;
    for (const PointF& c : corners) {
        const PointF p = t.map(c);
        minX = std::min(minX, p.x);
        minY = std::min(minY, p.y);
        maxX = std::max(maxX, p.x);
        maxY = std::max(maxY, p.y);
    }
    // Do not round small numerical inaccuracies up to an extra pixel.
    const int l = int(std::floor(minX + 1e-6));
    const int tp = int(std::floor(minY + 1e-6));
    const int r = int(std::ceil(maxX - 1e-6));
    const int b = int(std::ceil(maxY - 1e-6));
    return {l, tp, std::max(0, r - l), std::max(0, b - tp)};
}

Rect drawTransformed(TiledSurface& dst, const Rect& clip, const ImageBuffer& src, Point origin, const Affine& t,
                     Interpolation mode, bool gammaCorrect) {
    const Rect srcRect{origin.x, origin.y, src.width(), src.height()};
    const Rect area = mappedBounds(srcRect, t).intersected(clip).intersected(dst.bounds());
    if (area.isEmpty()) {
        return {};
    }
    std::vector<ColorBgra> line(static_cast<std::size_t>(area.width));
    if (t.isIntegerTranslation()) {
        // Pure translation: take the pixels over unchanged.
        const int dx = int(t.tx) + origin.x;
        const int dy = int(t.ty) + origin.y;
        for (int y = area.top(); y < area.bottom(); ++y) {
            const Rect row{area.x, y, area.width, 1};
            dst.readRect(row, line.data(), area.width);
            blendNormal(line.data(), src.row(y - dy) + (area.x - dx), area.width, 255);
            dst.writeRect(row, line.data(), area.width);
        }
        return area;
    }
    const Affine inv = t.inverted();
    std::vector<ColorBgra> over(static_cast<std::size_t>(area.width));
    for (int y = area.top(); y < area.bottom(); ++y) {
        const Rect row{area.x, y, area.width, 1};
        dst.readRect(row, line.data(), area.width);
        for (int x = area.left(); x < area.right(); ++x) {
            const PointF p = inv.map({x + 0.5, y + 0.5});
            over[std::size_t(x - area.x)] = sample(src, p.x - origin.x, p.y - origin.y, mode, gammaCorrect);
        }
        blendNormal(line.data(), over.data(), area.width, 255);
        dst.writeRect(row, line.data(), area.width);
    }
    return area;
}

Selection transformSelection(const Selection& selection, const Affine& t, const Rect& clip) {
    if (selection.isEmpty()) {
        return {};
    }
    if (t.isIntegerTranslation()) {
        return selection.translated(int(t.tx), int(t.ty)).clipped(clip);
    }
    const Rect area = mappedBounds(selection.bounds(), t).intersected(clip);
    if (area.isEmpty()) {
        return {};
    }
    const Affine inv = t.inverted();
    std::vector<std::uint8_t> mask(static_cast<std::size_t>(area.width) * static_cast<std::size_t>(area.height));
    for (int y = 0; y < area.height; ++y) {
        for (int x = 0; x < area.width; ++x) {
            const PointF p = inv.map({area.x + x + 0.5, area.y + y + 0.5});
            mask[std::size_t(y) * std::size_t(area.width) + std::size_t(x)] =
                selection.contains(int(std::floor(p.x)), int(std::floor(p.y))) ? 1 : 0;
        }
    }
    return Selection::fromMask(mask, area.size()).translated(area.x, area.y);
}

} // namespace zen::core
