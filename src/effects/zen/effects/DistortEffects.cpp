// SPDX-License-Identifier: GPL-3.0-or-later
// Effects ▸ Distort. Mappings based on own formulas; matching against the
// original ⚠︎.
#include <zen/effects/EffectKit.h>

#include <numbers>

namespace zen::effects {
namespace {

constexpr double kPi = std::numbers::pi;
using C = core::ColorBgra;
constexpr const char* kDistort = "Distort";

EdgeBehavior edgeOf(const RenderContext& ctx) { return edgeFromChoice(ctx.values.choice("edge")); }
double halfMin(const RenderContext& ctx) { return std::min(ctx.env.bounds.width, ctx.env.bounds.height) / 2.0; }

void dents(const RenderContext& ctx) {
    const double scale = std::max(0.5, ctx.values.number("scale"));
    const double refraction = ctx.values.number("refraction") / 10.0;
    const int detail = std::clamp(int(std::lround(ctx.values.number("detail") / 2)), 1, 8);
    const double roughness = std::clamp(ctx.values.number("roughness") / 20.0, 0.05, 0.95);
    const double a = ctx.values.number("angle") * kPi / 180;
    const std::uint32_t seed = ctx.values.seed("seed");
    renderMapped(ctx, ctx.values.integer("quality"), EdgeBehavior::Clamp, [&](double& x, double& y) {
        const double u = (x * std::cos(a) + y * std::sin(a)) / scale;
        const double v = (-x * std::sin(a) + y * std::cos(a)) / scale;
        x += fbm(u, v, detail, roughness, seed) * refraction * scale / 2;
        y += fbm(u + 31.7, v + 17.3, detail, roughness, seed + 5) * refraction * scale / 2;
        return true;
    });
}

void pixelate(const RenderContext& ctx) {
    const int size = std::max(1, ctx.values.integer("cellSize"));
    const core::PointF anchor = ctx.values.point("anchor");
    const core::Rect& b = ctx.env.bounds;
    // align the grid to the anchor (−1 … 1 across the area)
    const double ox = b.x + (anchor.x + 1) / 2 * b.width;
    const double oy = b.y + (anchor.y + 1) / 2 * b.height;
    const bool nearestDown = ctx.values.choice("downsample") == 1;
    const bool bilinearUp = ctx.values.choice("upsample") == 1;
    auto cellColor = [&](int cx, int cy) {
        const int x0 = int(std::floor(ox + cx * size)), y0 = int(std::floor(oy + cy * size));
        if (nearestDown) {
            return clampedAt(ctx.src, x0 + size / 2, y0 + size / 2);
        }
        Accum acc;
        for (int y = y0; y < y0 + size; ++y) {
            for (int x = x0; x < x0 + size; ++x) {
                acc.add(clampedAt(ctx.src, x, y), 1);
            }
        }
        return acc.result();
    };
    for (int y = ctx.rect.top(); y < ctx.rect.bottom(); ++y) {
        for (int x = ctx.rect.left(); x < ctx.rect.right(); ++x) {
            const double fx = (x + 0.5 - ox) / size, fy = (y + 0.5 - oy) / size;
            const int cx = int(std::floor(fx)), cy = int(std::floor(fy));
            if (!bilinearUp) {
                ctx.dst.at(x, y) = cellColor(cx, cy);
                continue;
            }
            const double tx = fx - cx - 0.5, ty = fy - cy - 0.5;
            const int nx = tx < 0 ? cx - 1 : cx + 1, ny = ty < 0 ? cy - 1 : cy + 1;
            const double ax = std::abs(tx), ay = std::abs(ty);
            Accum acc;
            acc.add(cellColor(cx, cy), (1 - ax) * (1 - ay));
            acc.add(cellColor(nx, cy), ax * (1 - ay));
            acc.add(cellColor(cx, ny), (1 - ax) * ay);
            acc.add(cellColor(nx, ny), ax * ay);
            ctx.dst.at(x, y) = acc.result();
        }
    }
}

void tileReflection(const RenderContext& ctx) {
    const double a = ctx.values.number("angle") * kPi / 180;
    const double size = std::max(2.0, ctx.values.number("tileSize"));
    const double curvature = ctx.values.number("curvature");
    const core::PointF c = panCenter(ctx, "offset");
    const double ca = std::cos(a), sa = std::sin(a);
    renderMapped(ctx, ctx.values.integer("quality"), edgeOf(ctx), [&](double& x, double& y) {
        const double dx = x - c.x, dy = y - c.y;
        const double u = dx * ca + dy * sa, v = -dx * sa + dy * ca;
        // each tile acts like a lens: distorted toward the center, continuous at the edge
        const double cu = (std::floor(u / size) + 0.5) * size, cv = (std::floor(v / size) + 0.5) * size;
        const double fu = (u - cu) / size, fv = (v - cv) / size; // −0.5 … 0.5
        const double k = curvature / 20.0;
        const double su = cu + fu * size * (1 - k * std::cos(fu * kPi) * std::cos(fv * kPi));
        const double sv = cv + fv * size * (1 - k * std::cos(fu * kPi) * std::cos(fv * kPi));
        x = c.x + su * ca - sv * sa;
        y = c.y + su * sa + sv * ca;
        return true;
    });
}

/// Jittered grid points (Voronoi) – nearest point to (x, y).
struct Site {
    double x, y;
    int cx, cy;
};
Site nearestSite(double x, double y, double cell, std::uint32_t seed, double* secondDist = nullptr) {
    const int cx = int(std::floor(x / cell)), cy = int(std::floor(y / cell));
    Site best{0, 0, 0, 0};
    double d1 = 1e300, d2 = 1e300;
    for (int j = -1; j <= 1; ++j) {
        for (int i = -1; i <= 1; ++i) {
            const int gx = cx + i, gy = cy + j;
            const double sx = (gx + hashNoise(gx, gy, seed)) * cell;
            const double sy = (gy + hashNoise(gx, gy, seed + 1)) * cell;
            const double d = std::hypot(sx - x, sy - y);
            if (d < d1) {
                d2 = d1;
                d1 = d;
                best = {sx, sy, gx, gy};
            } else if (d < d2) {
                d2 = d;
            }
        }
    }
    if (secondDist) {
        *secondDist = d2 - d1;
    }
    return best;
}

void crystallize(const RenderContext& ctx) {
    const double cell = std::max(2.0, ctx.values.number("cellSize"));
    const std::uint32_t seed = ctx.values.seed("seed");
    const int q = std::clamp(ctx.values.integer("quality"), 1, 5);
    for (int y = ctx.rect.top(); y < ctx.rect.bottom(); ++y) {
        for (int x = ctx.rect.left(); x < ctx.rect.right(); ++x) {
            Accum acc;
            for (int sy = 0; sy < q; ++sy) {
                for (int sx = 0; sx < q; ++sx) {
                    const Site s = nearestSite(x + (sx + 0.5) / q, y + (sy + 0.5) / q, cell, seed);
                    acc.add(clampedAt(ctx.src, int(s.x), int(s.y)), 1);
                }
            }
            ctx.dst.at(x, y) = acc.result();
        }
    }
}

void sphere(const RenderContext& ctx) {
    const double amount = ctx.values.number("amount") / 100.0;
    const double radius = std::max(1.0, ctx.values.number("radius") / 100.0 * halfMin(ctx));
    const core::PointF c = panCenter(ctx, "center");
    renderMapped(ctx, ctx.values.integer("quality"), edgeOf(ctx), [&](double& x, double& y) {
        const double dx = x - c.x, dy = y - c.y;
        const double r = std::hypot(dx, dy) / radius;
        if (r >= 1 || r <= 0) {
            return true;
        }
        // Refraction on a sphere: distance to the center distorted via asin
        const double bent = std::asin(r) / (kPi / 2);
        const double s = 1 + (bent / r - 1) * amount;
        x = c.x + dx * s;
        y = c.y + dy * s;
        return true;
    });
}

void frostedGlass(const RenderContext& ctx) {
    const double maxR = ctx.values.number("maxRadius");
    const double minR = std::min(maxR, ctx.values.number("minRadius"));
    const double diffusion = ctx.values.number("diffusion");
    const int smoothing = std::max(1, ctx.values.integer("smoothing"));
    const std::uint32_t seed = ctx.values.seed("seed");
    for (int y = ctx.rect.top(); y < ctx.rect.bottom(); ++y) {
        for (int x = ctx.rect.left(); x < ctx.rect.right(); ++x) {
            Accum acc;
            for (int k = 0; k < smoothing; ++k) {
                const double a = hashNoise(x, y, seed + std::uint32_t(k) * 17) * 2 * kPi;
                const double r = (minR + (maxR - minR) * hashNoise(x, y, seed + std::uint32_t(k) * 17 + 3)) * diffusion;
                acc.add(clampedAt(ctx.src, int(std::lround(x + std::cos(a) * r)), int(std::lround(y + std::sin(a) * r))), 1);
            }
            ctx.dst.at(x, y) = acc.result();
        }
    }
}

void morphology(const RenderContext& ctx) {
    const int rw = std::max(0, ctx.values.integer("width") / 2);
    const int rh = std::max(0, ctx.values.integer("height") / 2);
    const int mode = ctx.values.choice("mode");
    // 0 dilate (maximum), 1 erode (minimum), 2 open, 3 close
    auto pass = [&](const core::ImageBuffer& in, bool maximum, int x, int y) {
        C best = maximum ? C{0, 0, 0, 0} : C{255, 255, 255, 255};
        for (int dy = -rh; dy <= rh; ++dy) {
            for (int dx = -rw; dx <= rw; ++dx) {
                const C p = clampedAt(in, x + dx, y + dy);
                if (maximum) {
                    best = {std::max(best.b, p.b), std::max(best.g, p.g), std::max(best.r, p.r), std::max(best.a, p.a)};
                } else {
                    best = {std::min(best.b, p.b), std::min(best.g, p.g), std::min(best.r, p.r), std::min(best.a, p.a)};
                }
            }
        }
        return best;
    };
    if (mode <= 1) {
        for (int y = ctx.rect.top(); y < ctx.rect.bottom(); ++y) {
            for (int x = ctx.rect.left(); x < ctx.rect.right(); ++x) {
                ctx.dst.at(x, y) = pass(ctx.src, mode == 0, x, y);
            }
        }
        return;
    }
    // Open/close: first pass on the band plus margin
    const core::Rect ext = core::Rect{ctx.rect.x - rw, ctx.rect.y - rh, ctx.rect.width + 2 * rw, ctx.rect.height + 2 * rh}
                               .intersected(core::Rect::fromSize(ctx.src.size));
    core::ImageBuffer tmp(core::Size{ext.width, ext.height});
    for (int y = ext.top(); y < ext.bottom(); ++y) {
        for (int x = ext.left(); x < ext.right(); ++x) {
            tmp.at(x - ext.x, y - ext.y) = pass(ctx.src, mode == 3, x, y);
        }
    }
    // second pass in the local buffer (coordinates relative to ext)
    for (int y = ctx.rect.top(); y < ctx.rect.bottom(); ++y) {
        for (int x = ctx.rect.left(); x < ctx.rect.right(); ++x) {
            ctx.dst.at(x, y) = pass(tmp, mode != 3, x - ext.x, y - ext.y);
        }
    }
}

void polarInversion(const RenderContext& ctx) {
    const double amount = std::max(0.01, ctx.values.number("scale"));
    const core::PointF c = panCenter(ctx, "offset");
    const double norm = halfMin(ctx);
    renderMapped(ctx, ctx.values.integer("quality"), edgeOf(ctx), [&](double& x, double& y) {
        const double dx = (x - c.x) / norm, dy = (y - c.y) / norm;
        const double r2 = dx * dx + dy * dy;
        if (r2 < 1e-9) {
            return false;
        }
        x = c.x + dx / r2 * amount * norm;
        y = c.y + dy / r2 * amount * norm;
        return true;
    });
}

void twist(const RenderContext& ctx) {
    const double amount = ctx.values.number("amount");
    const double size = std::max(0.01, ctx.values.number("size"));
    const core::PointF c = panCenter(ctx, "center");
    const double radius = halfMin(ctx) * size;
    renderMapped(ctx, ctx.values.integer("quality"), EdgeBehavior::Clamp, [&](double& x, double& y) {
        const double dx = x - c.x, dy = y - c.y;
        const double r = std::hypot(dx, dy);
        if (r >= radius) {
            return true;
        }
        const double t = 1 - r / radius;
        const double a = amount / 30.0 * t * t * kPi / 2;
        const double ca = std::cos(a), sa = std::sin(a);
        x = c.x + dx * ca - dy * sa;
        y = c.y + dx * sa + dy * ca;
        return true;
    });
}

double waveform(int shape, double phase) {
    const double t = phase / (2 * kPi) - std::floor(phase / (2 * kPi));
    switch (shape) {
    case 1: return 1 - 4 * std::abs(t - 0.5);    // triangle
    case 2: return t < 0.5 ? 1 : -1;             // square
    case 3: return 2 * t - 1;                     // sawtooth
    default: return std::sin(phase);              // sine
    }
}

void waves(const RenderContext& ctx) {
    const int pattern = ctx.values.choice("pattern");
    const int shape = ctx.values.choice("waveform");
    const double amp = ctx.values.number("amplitude");
    const double length = std::max(1.0, ctx.values.number("wavelength"));
    const int lobes = ctx.values.integer("lobes");
    const double damping = ctx.values.number("damping");
    const double a = ctx.values.number("angle") * kPi / 180;
    const double phase = ctx.values.number("phase") * kPi / 180;
    const core::PointF c = panCenter(ctx, "center");
    const double norm = halfMin(ctx);
    renderMapped(ctx, ctx.values.integer("quality"), edgeOf(ctx), [&](double& x, double& y) {
        if (pattern == 0) { // Linear: offset across the wave direction
            const double u = x * std::cos(a) - y * std::sin(a);
            const double off = amp * waveform(shape, u / length * 2 * kPi + phase);
            x += -std::sin(a) * off;
            y += -std::cos(a) * off;
            return true;
        }
        const double dx = x - c.x, dy = y - c.y;
        const double r = std::hypot(dx, dy);
        if (r < 1e-9) {
            return true;
        }
        const double fade = std::exp(-damping * r / norm);
        if (pattern == 1) { // Radial: rings
            const double off = amp * fade * waveform(shape, r / length * 2 * kPi + phase);
            x += dx / r * off;
            y += dy / r * off;
        } else { // Lobes: rotation depending on the angle
            const double ang = std::atan2(dy, dx) - a;
            const double off = amp * fade * waveform(shape, ang * lobes + phase) / std::max(1.0, r) * 4;
            const double ca = std::cos(off / 4), sa = std::sin(off / 4);
            x = c.x + dx * ca - dy * sa;
            y = c.y + dx * sa + dy * ca;
        }
        return true;
    });
}

void bulge(const RenderContext& ctx) {
    const double amount = ctx.values.number("amount");
    const core::PointF c = panCenter(ctx, "center");
    const double radius = halfMin(ctx);
    renderMapped(ctx, ctx.values.integer("quality"), edgeOf(ctx), [&](double& x, double& y) {
        const double dx = x - c.x, dy = y - c.y;
        const double r = std::hypot(dx, dy) / radius;
        if (r >= 1) {
            return true;
        }
        const double s = 1 - amount * (1 - r * r) * 0.75;
        x = c.x + dx * s;
        y = c.y + dy * s;
        return true;
    });
}

Property quality() { return Property::integer("quality", "Quality", 1, 5, 2); }
Property edge(int def) { return Property::choice("edge", "Edge behavior", edgeChoices(), def); }

} // namespace

void registerDistortEffects(EffectRegistry& r) {
    auto add = [&](const char* id, const char* inv, const char* name, PropertySchema schema, SimpleEffect::RenderFn fn) {
        r.add(std::make_unique<SimpleEffect>(effectInfo(id, inv, name, kDistort), std::move(schema), std::move(fn)));
    };
    add("dents", "FX-DIST-02", "Dents",
        {Property::real("scale", "Scale", 1, 200, 25, 2), Property::real("refraction", "Refraction", 0, 200, 50, 2),
         Property::real("detail", "Detail", 0, 16, 10, 2), Property::real("roughness", "Turbulence", 0, 20, 10, 2),
         Property::angle("angle", "Angle", 0), quality(), Property::seed("seed")},
        dents);
    add("pixelate", "FX-DIST-04", "Pixelate",
        {Property::integer("cellSize", "Cell size", 1, 100, 2), Property::pan("anchor", "Anchor"),
         Property::choice("downsample", "Downsample", {"Multisample bilinear", "Nearest Neighbor"}, 0),
         Property::choice("upsample", "Zoom In", {"Nearest Neighbor", "Bilinear"}, 0)},
        pixelate);
    add("tile-reflection", "FX-DIST-06", "Tile Reflection",
        {Property::angle("angle", "Angle", 30), Property::real("tileSize", "Tile size", 2, 200, 40, 2),
         Property::real("curvature", "Curvature", -100, 100, 8, 2), Property::pan("offset", "Offset"), edge(1), quality()},
        tileReflection);
    add("crystallize", "FX-DIST-08", "Crystallize",
        {Property::integer("cellSize", "Cell size", 2, 250, 8), quality(), Property::seed("seed")}, crystallize);
    add("sphere", "FX-DIST-09", "Spherize",
        {Property::real("amount", "Amount", -100, 100, 50, 2), Property::real("radius", "Radius", 1, 200, 100, 2),
         Property::pan("center", "Middle"), edge(0), quality()},
        sphere);
    add("frosted-glass", "FX-DIST-03", "Frosted Glass",
        {Property::real("maxRadius", "Maximum scatter radius", 0, 200, 3, 2),
         Property::real("minRadius", "Minimum scatter radius", 0, 200, 0, 2), Property::real("diffusion", "Diffusion", 0, 5, 1, 2),
         Property::integer("smoothing", "Smoothness", 1, 16, 2), Property::seed("seed")},
        frostedGlass);
    add("morphology", "FX-DIST-10", "Morphology",
        {Property::integer("width", "Width", 1, 100, 5), Property::integer("height", "Height", 1, 100, 5),
         Property::flag("linked", "Linked", true),
         Property::choice("mode", "Mode", {"Dilate", "Erode", "Open", "Close"}, 0)},
        morphology);
    add("polar-inversion", "FX-DIST-05", "Polar Inversion",
        {Property::real("scale", "Scale", 0.01, 4, 1, 2), Property::pan("offset", "Offset"), edge(1), quality()},
        polarInversion);
    add("twist", "FX-DIST-07", "Twist",
        {Property::integer("amount", "Strength / Direction", -200, 200, 30), Property::real("size", "Size", 0.01, 2, 1, 2),
         Property::pan("center", "Middle"), quality()},
        twist);
    add("waves", "FX-DIST-11", "Waves",
        {Property::choice("pattern", "Pattern", {"Linear", "Radial", "Lobes"}, 0),
         Property::choice("waveform", "Waveform", {"Sine", "Triangle", "Rectangle", "Sawtooth"}, 0),
         Property::real("amplitude", "Amplitude", -200, 200, 10, 2), Property::real("wavelength", "Wavelength", 1, 500, 10, 2),
         Property::integer("lobes", "Lobes", 1, 50, 6), Property::real("damping", "Damping", 0, 10, 0, 2),
         Property::angle("angle", "Angle", 0), Property::angle("phase", "Phase", 0), Property::pan("center", "Middle"),
         edge(1), quality()},
        waves);
    add("bulge", "FX-DIST-01", "Bulge",
        {Property::real("amount", "Bulge", -1, 1, 0.45, 2), Property::pan("center", "Centered"), edge(0), quality()},
        bulge);
}

} // namespace zen::effects
