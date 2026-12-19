// SPDX-License-Identifier: GPL-3.0-or-later
#include <zen/core/Raster.h>

#include <zen/core/Compositor.h>

#include <algorithm>
#include <cmath>

namespace zen::core {

namespace {

std::uint8_t toByte(double v) { return static_cast<std::uint8_t>(std::clamp(std::lround(v), 0L, 255L)); }

double smoothstep(double t) {
    t = std::clamp(t, 0.0, 1.0);
    return t * t * (3.0 - 2.0 * t);
}

double distanceToSegment(double px, double py, double x0, double y0, double x1, double y1) {
    const double dx = x1 - x0;
    const double dy = y1 - y0;
    const double len2 = dx * dx + dy * dy;
    double t = len2 > 0 ? ((px - x0) * dx + (py - y0) * dy) / len2 : 0.0;
    t = std::clamp(t, 0.0, 1.0);
    return std::hypot(px - (x0 + t * dx), py - (y0 + t * dy));
}

} // namespace

double brushCoverage(double distance, const BrushShape& brush) {
    const double r = std::max(0.5, brush.width / 2.0);
    const double h = std::clamp(brush.hardness, 0.0, 1.0);
    if (brush.antialias) {
        const double outer = r + 0.5;
        const double inner = std::max(0.0, r * h - 0.5);
        if (distance <= inner) {
            return 1.0;
        }
        if (distance >= outer) {
            return 0.0;
        }
        return 1.0 - smoothstep((distance - inner) / (outer - inner));
    }
    if (distance > r) {
        return 0.0;
    }
    const double inner = r * h;
    if (distance <= inner || inner >= r) {
        return 1.0;
    }
    return 1.0 - smoothstep((distance - inner) / (r - inner));
}

ColorBgra applyPaint(ColorBgra dst, ColorBgra color, std::uint8_t coverage, PaintBlend blend, BlendMode mode) {
    if (coverage == 0) {
        return dst;
    }
    switch (blend) {
    case PaintBlend::Normal: {
        ColorBgra src = color;
        src.a = static_cast<std::uint8_t>((color.a * coverage + 127) / 255);
        if (mode == BlendMode::Normal) {
            blendNormal(&dst, &src, 1, 255);
        } else {
            blendLayer(mode, &dst, &src, 1, 255);
        }
        return dst;
    }
    case PaintBlend::Overwrite: {
        // Interpolate premultiplied so transitions to transparency do not darken.
        const double t = coverage / 255.0;
        const double da = dst.a / 255.0;
        const double ca = color.a / 255.0;
        const double a = da + (ca - da) * t;
        if (a <= 0.0) {
            return ColorBgra::transparent();
        }
        auto channel = [&](std::uint8_t d, std::uint8_t c) {
            const double pd = d * da;
            const double pc = c * ca;
            return toByte((pd + (pc - pd) * t) / a);
        };
        return {channel(dst.b, color.b), channel(dst.g, color.g), channel(dst.r, color.r), toByte(a * 255.0)};
    }
    case PaintBlend::Erase:
        dst.a = static_cast<std::uint8_t>((dst.a * (255 - coverage) + 127) / 255);
        return dst;
    }
    return dst;
}

// --- StrokeRasterizer -------------------------------------------------------------------------

StrokeRasterizer::StrokeRasterizer(Document& document, int layerIndex, ColorBgra color, PaintBlend blend,
                                   BlendMode mode)
    : m_document(document), m_layerIndex(layerIndex), m_color(color), m_blend(blend), m_mode(mode),
      m_selection(document.selection()), m_before(document.layer(layerIndex).surface.snapshot()) {}

void StrokeRasterizer::cover(int x, int y, std::uint8_t coverage) {
    TiledSurface& surface = m_document.layer(m_layerIndex).surface;
    if (x < 0 || y < 0 || x >= surface.width() || y >= surface.height() || coverage == 0) {
        return;
    }
    if (!m_selection.isEmpty() && !m_selection.contains(x, y)) {
        return;
    }
    const int tx = x / kTileSize;
    const int ty = y / kTileSize;
    const int index = ty * surface.tilesX() + tx;
    auto& cov = m_coverage[index];
    if (cov.empty()) {
        cov.assign(static_cast<std::size_t>(kTileSize * kTileSize), 0);
    }
    const int lx = x - tx * kTileSize;
    const int ly = y - ty * kTileSize;
    std::uint8_t& slot = cov[static_cast<std::size_t>(ly * kTileSize + lx)];
    if (coverage <= slot) {
        return;
    }
    slot = coverage;
    const TilePtr& original = m_before[static_cast<std::size_t>(index)];
    const ColorBgra base = original ? original->row(ly)[lx] : ColorBgra::transparent();
    surface.mutableTile(tx, ty).row(ly)[lx] =
        m_painter ? m_painter(x, y, base, coverage)
                  : applyPaint(base, m_fill.hatch ? m_fill.at(x, y) : m_color, coverage, m_blend, m_mode);
}

ColorBgra StrokeRasterizer::beforePixel(int x, int y) const {
    const TiledSurface& surface = m_document.layer(m_layerIndex).surface;
    if (x < 0 || y < 0 || x >= surface.width() || y >= surface.height()) {
        return ColorBgra::transparent();
    }
    const int tx = x / kTileSize;
    const int ty = y / kTileSize;
    const TilePtr& tile = m_before[static_cast<std::size_t>(ty * surface.tilesX() + tx)];
    return tile ? tile->row(y - ty * kTileSize)[x - tx * kTileSize] : ColorBgra::transparent();
}

void StrokeRasterizer::addSegment(double x0, double y0, double x1, double y1, const BrushShape& brush) {
    const double extent = std::max(0.5, brush.width / 2.0) + 1.0;
    const int left = int(std::floor(std::min(x0, x1) - extent));
    const int top = int(std::floor(std::min(y0, y1) - extent));
    const int right = int(std::ceil(std::max(x0, x1) + extent));
    const int bottom = int(std::ceil(std::max(y0, y1) + extent));
    const Rect area = Rect{left, top, right - left + 1, bottom - top + 1}.intersected(m_document.bounds());
    for (int y = area.top(); y < area.bottom(); ++y) {
        for (int x = area.left(); x < area.right(); ++x) {
            const double d = distanceToSegment(x + 0.5, y + 0.5, x0, y0, x1, y1);
            const double c = brushCoverage(d, brush);
            if (c > 0.0) {
                cover(x, y, toByte(c * 255.0));
            }
        }
    }
    m_dirty = m_dirty.united(area);
    m_total = m_total.united(area);
}

void StrokeRasterizer::addMask(int x, int y, int w, int h, const std::vector<std::uint8_t>& mask) {
    if (w <= 0 || h <= 0 || mask.size() < std::size_t(w) * std::size_t(h)) {
        return;
    }
    for (int row = 0; row < h; ++row) {
        for (int col = 0; col < w; ++col) {
            const std::uint8_t c = mask[std::size_t(row) * std::size_t(w) + std::size_t(col)];
            if (c != 0) {
                cover(x + col, y + row, c);
            }
        }
    }
    const Rect area = Rect{x, y, w, h}.intersected(m_document.bounds());
    m_dirty = m_dirty.united(area);
    m_total = m_total.united(area);
}

void StrokeRasterizer::addPolygon(const std::vector<PointF>& points, bool antialias) {
    addPolygons({points}, antialias);
}

void StrokeRasterizer::addPolygons(const std::vector<std::vector<PointF>>& polygons, bool antialias) {
    double minX = 1e300, maxX = -1e300, minY = 1e300, maxY = -1e300;
    for (const auto& poly : polygons) {
        if (poly.size() < 3) {
            continue;
        }
        for (const PointF& p : poly) {
            minX = std::min(minX, p.x);
            maxX = std::max(maxX, p.x);
            minY = std::min(minY, p.y);
            maxY = std::max(maxY, p.y);
        }
    }
    if (minX > maxX) {
        return;
    }
    const Rect area = Rect{int(std::floor(minX)), int(std::floor(minY)), int(std::ceil(maxX)) - int(std::floor(minX)) + 1,
                           int(std::ceil(maxY)) - int(std::floor(minY)) + 1}
                          .intersected(m_document.bounds());
    if (area.isEmpty()) {
        return;
    }
    const int sub = antialias ? 4 : 1;
    std::vector<int> counts(std::size_t(area.width));
    std::vector<std::pair<double, int>> crossings;
    for (int y = area.top(); y < area.bottom(); ++y) {
        std::fill(counts.begin(), counts.end(), 0);
        for (int sy = 0; sy < sub; ++sy) {
            const double py = y + (sy + 0.5) / sub;
            crossings.clear();
            for (const auto& points : polygons) {
                const std::size_t n = points.size();
                if (n < 3) {
                    continue;
                }
                for (std::size_t i = 0; i < n; ++i) {
                    const PointF& a = points[i];
                    const PointF& b = points[(i + 1) % n];
                    if ((a.y <= py && b.y > py) || (b.y <= py && a.y > py)) {
                        const double x = a.x + (py - a.y) * (b.x - a.x) / (b.y - a.y);
                        crossings.emplace_back(x, b.y > a.y ? 1 : -1);
                    }
                }
            }
            std::sort(crossings.begin(), crossings.end());
            int winding = 0;
            for (std::size_t k = 0; k < crossings.size(); ++k) {
                winding += crossings[k].second;
                if (winding == 0 || k + 1 >= crossings.size()) {
                    continue;
                }
                const double xa = crossings[k].first;
                const double xb = crossings[k + 1].first;
                // Subsample points x + (i + 0.5) / sub in [xa, xb)
                const int first = int(std::ceil(xa * sub - 0.5));
                const int last = int(std::ceil(xb * sub - 0.5)); // exclusive
                for (int s = std::max(first, area.left() * sub); s < std::min(last, area.right() * sub); ++s) {
                    ++counts[std::size_t(s / sub - area.left())];
                }
            }
        }
        for (int x = area.left(); x < area.right(); ++x) {
            const int c = counts[std::size_t(x - area.left())];
            if (c > 0) {
                cover(x, y, toByte(255.0 * c / (sub * sub)));
            }
        }
    }
    m_dirty = m_dirty.united(area);
    m_total = m_total.united(area);
}

void StrokeRasterizer::addPixelLine(int x0, int y0, int x1, int y1) {
    // Bresenham: gapless 1 px line without antialiasing.
    const int dx = std::abs(x1 - x0);
    const int dy = -std::abs(y1 - y0);
    const int sx = x0 < x1 ? 1 : -1;
    const int sy = y0 < y1 ? 1 : -1;
    int err = dx + dy;
    int x = x0;
    int y = y0;
    while (true) {
        cover(x, y, 255);
        if (x == x1 && y == y1) {
            break;
        }
        const int e2 = 2 * err;
        if (e2 >= dy) {
            err += dy;
            x += sx;
        }
        if (e2 <= dx) {
            err += dx;
            y += sy;
        }
    }
    const Rect area = Rect{std::min(x0, x1), std::min(y0, y1), dx + 1, -dy + 1}.intersected(m_document.bounds());
    m_dirty = m_dirty.united(area);
    m_total = m_total.united(area);
}

Rect StrokeRasterizer::takeDirtyRect() {
    const Rect r = m_dirty;
    m_dirty = {};
    return r;
}

void StrokeRasterizer::revert() {
    TiledSurface& surface = m_document.layer(m_layerIndex).surface;
    for (const auto& [index, coverage] : m_coverage) {
        surface.setTileAt(index, m_before[static_cast<std::size_t>(index)]);
    }
    m_coverage.clear();
    m_dirty = m_total;
}

// --- Fill -------------------------------------------------------------------------------------

namespace {
/// Premultiplied channels (tolerance alpha mode "Premultiplied").
ColorBgra premul(ColorBgra c) {
    return ColorBgra{std::uint8_t((c.b * c.a + 127) / 255), std::uint8_t((c.g * c.a + 127) / 255),
                     std::uint8_t((c.r * c.a + 127) / 255), c.a};
}
} // namespace

ColorBgra recolorPixel(ColorBgra base, ColorBgra sample, ColorBgra replacement, double tolerance,
                       bool premultiplied, std::uint8_t coverage) {
    const bool similar = premultiplied ? colorsSimilar(premul(base), premul(sample), tolerance)
                                       : colorsSimilar(base, sample, tolerance);
    if (!similar || coverage == 0) {
        return base;
    }
    const auto shift = [](int b, int s, int r) { return std::clamp(r + (b - s), 0, 255); };
    const ColorBgra target{std::uint8_t(shift(base.b, sample.b, replacement.b)),
                           std::uint8_t(shift(base.g, sample.g, replacement.g)),
                           std::uint8_t(shift(base.r, sample.r, replacement.r)), base.a};
    const auto mix = [coverage](int from, int to) { return std::uint8_t(from + ((to - from) * coverage + (to >= from ? 127 : -127)) / 255); };
    return {mix(base.b, target.b), mix(base.g, target.g), mix(base.r, target.r), base.a};
}

bool colorsSimilar(ColorBgra a, ColorBgra b, double tolerance) {
    const int diff = std::max({std::abs(a.b - b.b), std::abs(a.g - b.g), std::abs(a.r - b.r), std::abs(a.a - b.a)});
    return diff <= tolerance * 255.0 + 1e-9;
}

std::vector<std::uint8_t> floodMask(const std::vector<ColorBgra>& pixels, Size size, Point seed, double tolerance,
                                    FloodMode mode, bool premultiplied) {
    std::vector<std::uint8_t> mask(static_cast<std::size_t>(size.width) * static_cast<std::size_t>(size.height), 0);
    if (!Rect::fromSize(size).contains(seed)) {
        return mask;
    }
    const auto at = [&](int x, int y) { return static_cast<std::size_t>(y) * static_cast<std::size_t>(size.width) + static_cast<std::size_t>(x); };
    const ColorBgra target = premultiplied ? premul(pixels[at(seed.x, seed.y)]) : pixels[at(seed.x, seed.y)];
    const auto similar = [&](ColorBgra c) { return colorsSimilar(premultiplied ? premul(c) : c, target, tolerance); };
    if (mode == FloodMode::Global) {
        for (std::size_t i = 0; i < pixels.size(); ++i) {
            mask[i] = similar(pixels[i]) ? 1 : 0;
        }
        return mask;
    }
    // Scanline flood fill with a stack (no recursion, also for large images).
    std::vector<Point> stack{seed};
    auto matches = [&](int x, int y) { return !mask[at(x, y)] && similar(pixels[at(x, y)]); };
    while (!stack.empty()) {
        const Point p = stack.back();
        stack.pop_back();
        if (!matches(p.x, p.y)) {
            continue;
        }
        int left = p.x;
        while (left > 0 && matches(left - 1, p.y)) {
            --left;
        }
        int right = p.x;
        while (right + 1 < size.width && matches(right + 1, p.y)) {
            ++right;
        }
        for (int x = left; x <= right; ++x) {
            mask[at(x, p.y)] = 1;
        }
        for (int ny : {p.y - 1, p.y + 1}) {
            if (ny < 0 || ny >= size.height) {
                continue;
            }
            bool inRun = false;
            for (int x = left; x <= right; ++x) {
                const bool m = matches(x, ny);
                if (m && !inRun) {
                    stack.push_back({x, ny});
                }
                inRun = m;
            }
        }
    }
    return mask;
}

Rect fillMask(TiledSurface& surface, const std::vector<std::uint8_t>& mask, ColorBgra color, PaintBlend blend,
              BlendMode mode, const PaintFill& fill) {
    Rect dirty;
    const int w = surface.width();
    for (int ty = 0; ty < surface.tilesY(); ++ty) {
        for (int tx = 0; tx < surface.tilesX(); ++tx) {
            const Rect r = surface.tileRect(tx, ty);
            bool any = false;
            for (int y = r.top(); y < r.bottom() && !any; ++y) {
                const auto* row = mask.data() + static_cast<std::size_t>(y) * static_cast<std::size_t>(w);
                any = std::any_of(row + r.left(), row + r.right(), [](std::uint8_t m) { return m != 0; });
            }
            if (!any) {
                continue;
            }
            TileData& tile = surface.mutableTile(tx, ty);
            for (int y = r.top(); y < r.bottom(); ++y) {
                const auto* row = mask.data() + static_cast<std::size_t>(y) * static_cast<std::size_t>(w);
                ColorBgra* out = tile.row(y - r.top());
                for (int x = r.left(); x < r.right(); ++x) {
                    if (row[x]) {
                        out[x - r.left()] =
                            applyPaint(out[x - r.left()], fill.hatch ? fill.at(x, y) : color, 255, blend, mode);
                    }
                }
            }
            dirty = dirty.united(r);
        }
    }
    return dirty;
}

ColorBgra sampleAverage(const std::vector<ColorBgra>& pixels, Size imageSize, Point center, int size) {
    const int half = std::max(0, size / 2);
    const Rect area =
        Rect{center.x - half, center.y - half, 2 * half + 1, 2 * half + 1}.intersected(Rect::fromSize(imageSize));
    if (area.isEmpty()) {
        return ColorBgra::transparent();
    }
    double b = 0;
    double g = 0;
    double r = 0;
    double a = 0;
    for (int y = area.top(); y < area.bottom(); ++y) {
        for (int x = area.left(); x < area.right(); ++x) {
            const ColorBgra c = pixels[static_cast<std::size_t>(y) * static_cast<std::size_t>(imageSize.width) + static_cast<std::size_t>(x)];
            b += c.b * c.a;
            g += c.g * c.a;
            r += c.r * c.a;
            a += c.a;
        }
    }
    const double n = double(area.width) * area.height;
    if (a <= 0) {
        return ColorBgra::transparent();
    }
    return {toByte(b / a), toByte(g / a), toByte(r / a), toByte(a / n)};
}

} // namespace zen::core
