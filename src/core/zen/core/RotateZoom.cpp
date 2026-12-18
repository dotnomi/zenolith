// SPDX-License-Identifier: GPL-3.0-or-later
#include <zen/core/RotateZoom.h>

#include <zen/core/SelectionOperations.h>
#include <zen/core/TileDiffHistoryItem.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>

namespace zen::core {

namespace {

struct Premul {
    float b = 0, g = 0, r = 0, a = 0;
};

Premul premul(ColorBgra c) {
    const float a = c.a / 255.0f;
    return {c.b * a, c.g * a, c.r * a, float(c.a)};
}

/// Coordinate according to the tiling mode; −1 = outside.
int wrap(int i, int n, RotateZoom::Tiling tiling) {
    switch (tiling) {
    case RotateZoom::Tiling::Repeat:
        return ((i % n) + n) % n;
    case RotateZoom::Tiling::Mirror: {
        const int period = 2 * n;
        int m = ((i % period) + period) % period;
        return m < n ? m : period - 1 - m;
    }
    default:
        return (i >= 0 && i < n) ? i : -1;
    }
}

Premul fetch(const ImageBuffer& src, int x, int y, RotateZoom::Tiling tiling) {
    const int sx = wrap(x, src.width(), tiling);
    const int sy = wrap(y, src.height(), tiling);
    if (sx < 0 || sy < 0) {
        return {};
    }
    return premul(src.row(sy)[sx]);
}

Premul sampleAt(const ImageBuffer& src, double x, double y, const RotateZoom& p) {
    if (p.nearest) {
        return fetch(src, int(std::floor(x)), int(std::floor(y)), p.tiling);
    }
    const double fx = x - 0.5;
    const double fy = y - 0.5;
    const int x0 = int(std::floor(fx));
    const int y0 = int(std::floor(fy));
    const float tx = float(fx - x0);
    const float ty = float(fy - y0);
    const Premul c00 = fetch(src, x0, y0, p.tiling);
    const Premul c10 = fetch(src, x0 + 1, y0, p.tiling);
    const Premul c01 = fetch(src, x0, y0 + 1, p.tiling);
    const Premul c11 = fetch(src, x0 + 1, y0 + 1, p.tiling);
    auto mix = [&](float Premul::*ch) {
        const float top = c00.*ch + (c10.*ch - c00.*ch) * tx;
        const float bottom = c01.*ch + (c11.*ch - c01.*ch) * tx;
        return top + (bottom - top) * ty;
    };
    return {mix(&Premul::b), mix(&Premul::g), mix(&Premul::r), mix(&Premul::a)};
}

} // namespace

ImageBuffer rotateZoom(const ImageBuffer& src, const RotateZoom& p) {
    if (p.isIdentity()) {
        return src;
    }
    ImageBuffer out(src.size);
    const int w = src.width();
    const int h = src.height();
    if (w <= 0 || h <= 0) {
        return out;
    }
    constexpr double deg = std::numbers::pi / 180.0;
    const double cx = w / 2.0;
    const double cy = h / 2.0;
    const double offX = p.panX / 10.0 * cx;
    const double offY = p.panY / 10.0 * cy;
    const double zoom = std::clamp(p.zoom, 1e-3, 1e3);
    // Rotation in the plane (positive = counterclockwise, y pointing down)
    const double ca = std::cos(-p.angle * deg);
    const double sa = std::sin(-p.angle * deg);
    // Tilt: rotate the plane around an axis in direction tiltAngle, project with perspective.
    const double t = std::clamp(p.tilt, 0.0, 89.9) * deg;
    const double ux = std::cos(p.tiltAngle * deg); // tilt axis
    const double uy = std::sin(p.tiltAngle * deg);
    const double ct = std::cos(t);
    const double st = std::sin(t);
    // Rodrigues: image of the unit vectors e1 = (1,0,0), e2 = (0,1,0)
    auto rot = [&](double vx, double vy) {
        const double dot = ux * vx + uy * vy;
        // v·cos + (u×v)·sin + u(u·v)(1−cos); u = (ux, uy, 0), v = (vx, vy, 0)
        const double crossZ = ux * vy - uy * vx;
        return std::array<double, 3>{vx * ct + ux * dot * (1 - ct), vy * ct + uy * dot * (1 - ct), crossZ * st};
    };
    const auto e1 = rot(1, 0);
    const auto e2 = rot(0, 1);
    const double f = 1.5 * std::max(w, h); // focal length ⚠︎
    const int q = std::clamp(p.quality, 1, 8);
    const float weight = 1.0f / float(q * q);

    for (int y = 0; y < h; ++y) {
        ColorBgra* row = out.row(y);
        for (int x = 0; x < w; ++x) {
            Premul acc;
            for (int j = 0; j < q; ++j) {
                for (int i = 0; i < q; ++i) {
                    // Screen point relative to the center, without pan and zoom
                    const double sx = (x + (i + 0.5) / q - cx - offX) / zoom;
                    const double sy = (y + (j + 0.5) / q - cy - offY) / zoom;
                    double u = sx;
                    double v = sy;
                    if (t > 0) {
                        // (f·e1.xy − s·e1.z) u + (f·e2.xy − s·e2.z) v = f·s
                        const double a11 = f * e1[0] - sx * e1[2];
                        const double a12 = f * e2[0] - sx * e2[2];
                        const double a21 = f * e1[1] - sy * e1[2];
                        const double a22 = f * e2[1] - sy * e2[2];
                        const double det = a11 * a22 - a12 * a21;
                        if (std::abs(det) < 1e-9) {
                            continue;
                        }
                        u = (f * sx * a22 - a12 * f * sy) / det;
                        v = (a11 * f * sy - a21 * f * sx) / det;
                        if (f + u * e1[2] + v * e2[2] <= 1e-6) { // behind the camera
                            continue;
                        }
                    }
                    const double px = ca * u - sa * v + cx;
                    const double py = sa * u + ca * v + cy;
                    const Premul c = sampleAt(src, px, py, p);
                    acc.b += c.b;
                    acc.g += c.g;
                    acc.r += c.r;
                    acc.a += c.a;
                }
            }
            const float a = acc.a * weight;
            if (a <= 0.5f / 255.0f) {
                row[x] = ColorBgra::transparent();
                continue;
            }
            const float inv = 1.0f / (a / 255.0f);
            auto ch = [&](float v) { return static_cast<std::uint8_t>(std::clamp(v * weight * inv + 0.5f, 0.0f, 255.0f)); };
            row[x] = {ch(acc.b), ch(acc.g), ch(acc.r), static_cast<std::uint8_t>(std::clamp(a + 0.5f, 0.0f, 255.0f))};
        }
    }
    return out;
}

void writeLayerPixels(Document& document, int layerIndex, const ImageBuffer& pixels) {
    TiledSurface& surface = document.layer(layerIndex).surface;
    const Rect area = document.selection().isEmpty() ? document.bounds()
                                                     : document.selection().bounds().intersected(document.bounds());
    forEachEditableSpan(document.selection(), area, [&](int y, int x0, int x1) {
        surface.writeRect({x0, y, x1 - x0, 1}, pixels.row(y) + x0, x1 - x0);
    });
    document.notifyPixelsChanged(layerIndex, area);
}

bool rotateZoomLayer(Document& document, const RotateZoom& params) {
    if (params.isIdentity()) {
        return false;
    }
    const int index = document.activeLayerIndex();
    TiledSurface& surface = document.layer(index).surface;
    const auto before = surface.snapshot();
    writeLayerPixels(document, index, rotateZoom(readSurface(surface), params));
    auto item = TileDiffHistoryItem::create("Rotate / Zoom", "rotateCW", index, before, surface);
    if (!item) {
        return false;
    }
    document.history().push(std::move(item));
    return true;
}

} // namespace zen::core
