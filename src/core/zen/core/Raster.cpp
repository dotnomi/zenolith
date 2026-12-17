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

ColorBgra applyPaint(ColorBgra dst, ColorBgra color, std::uint8_t coverage, PaintBlend blend) {
    if (coverage == 0) {
        return dst;
    }
    switch (blend) {
    case PaintBlend::Normal: {
        ColorBgra src = color;
        src.a = static_cast<std::uint8_t>((color.a * coverage + 127) / 255);
        blendNormal(&dst, &src, 1, 255);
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

StrokeRasterizer::StrokeRasterizer(Document& document, int layerIndex, ColorBgra color, PaintBlend blend)
    : m_document(document), m_layerIndex(layerIndex), m_color(color), m_blend(blend),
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
    surface.mutableTile(tx, ty).row(ly)[lx] = applyPaint(base, m_color, coverage, m_blend);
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

bool colorsSimilar(ColorBgra a, ColorBgra b, double tolerance) {
    const int diff = std::max({std::abs(a.b - b.b), std::abs(a.g - b.g), std::abs(a.r - b.r), std::abs(a.a - b.a)});
    return diff <= tolerance * 255.0 + 1e-9;
}

std::vector<std::uint8_t> floodMask(const std::vector<ColorBgra>& pixels, Size size, Point seed, double tolerance,
                                    FloodMode mode) {
    std::vector<std::uint8_t> mask(static_cast<std::size_t>(size.width) * static_cast<std::size_t>(size.height), 0);
    if (!Rect::fromSize(size).contains(seed)) {
        return mask;
    }
    const auto at = [&](int x, int y) { return static_cast<std::size_t>(y) * static_cast<std::size_t>(size.width) + static_cast<std::size_t>(x); };
    const ColorBgra target = pixels[at(seed.x, seed.y)];
    if (mode == FloodMode::Global) {
        for (std::size_t i = 0; i < pixels.size(); ++i) {
            mask[i] = colorsSimilar(pixels[i], target, tolerance) ? 1 : 0;
        }
        return mask;
    }
    // Scanline flood fill with a stack (no recursion, also for large images).
    std::vector<Point> stack{seed};
    auto matches = [&](int x, int y) { return !mask[at(x, y)] && colorsSimilar(pixels[at(x, y)], target, tolerance); };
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

Rect fillMask(TiledSurface& surface, const std::vector<std::uint8_t>& mask, ColorBgra color, PaintBlend blend) {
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
                        out[x - r.left()] = applyPaint(out[x - r.left()], color, 255, blend);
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
