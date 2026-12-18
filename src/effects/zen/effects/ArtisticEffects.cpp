// SPDX-License-Identifier: GPL-3.0-or-later
// Effects ▸ Artistic. Own methods; matching against the original ⚠︎.
#include <zen/effects/EffectKit.h>

#include <numbers>

namespace zen::effects {
namespace {

constexpr double kPi = std::numbers::pi;
using C = core::ColorBgra;
using V = PropertyValues;

const core::ImageBuffer& prepared(const RenderContext& ctx) {
    return static_cast<const PreparedImage*>(ctx.prepared)->image;
}

// --- Pencil Sketch: grayscale dodge with a blurred negative ---------------------------------
std::shared_ptr<const void> pencilPrepare(const core::ImageBuffer& src, const V& v, const EffectEnvironment& env) {
    core::ImageBuffer neg = src;
    const core::Rect& b = env.bounds;
    const int pad = int(v.number("thickness") * 3) + 2;
    const core::Rect ext = core::Rect{b.x - pad, b.y - pad, b.width + 2 * pad, b.height + 2 * pad}
                               .intersected(core::Rect::fromSize(src.size));
    for (int y = ext.top(); y < ext.bottom(); ++y) {
        for (int x = ext.left(); x < ext.right(); ++x) {
            const auto l = std::uint8_t(255 - luma(src.at(x, y)));
            neg.at(x, y) = {l, l, l, 255};
        }
    }
    auto out = std::make_shared<PreparedImage>();
    out->image = blurredCopy(neg, v.number("thickness") * 2, b);
    return out;
}

void pencil(const RenderContext& ctx) {
    const auto& blur = prepared(ctx);
    const double range = ctx.values.number("range");
    for (int y = ctx.rect.top(); y < ctx.rect.bottom(); ++y) {
        for (int x = ctx.rect.left(); x < ctx.rect.right(); ++x) {
            const C c = ctx.src.at(x, y);
            const double l = luma(c);
            const double n = blur.at(x, y).r;
            const double dodge = n >= 255 ? 255 : std::min(255.0, l * 255 / (255 - n));
            const auto v = clamp8(dodge + range * 4);
            ctx.dst.at(x, y) = {v, v, v, c.a};
        }
    }
}

// --- Stained Glass: Voronoi cells with lead border and bevel --------------------------------
struct Cell {
    double x, y;
};
void nearestTwo(double x, double y, double size, std::uint32_t seed, Cell& a, double& d1, double& d2) {
    const int cx = int(std::floor(x / size)), cy = int(std::floor(y / size));
    d1 = d2 = 1e300;
    for (int j = -1; j <= 1; ++j) {
        for (int i = -1; i <= 1; ++i) {
            const int gx = cx + i, gy = cy + j;
            const Cell s{(gx + 0.15 + 0.7 * hashNoise(gx, gy, seed)) * size, (gy + 0.15 + 0.7 * hashNoise(gx, gy, seed + 9)) * size};
            const double d = std::hypot(s.x - x, s.y - y);
            if (d < d1) {
                d2 = d1;
                d1 = d;
                a = s;
            } else if (d < d2) {
                d2 = d;
            }
        }
    }
}

void stainedGlass(const RenderContext& ctx) {
    const double size = std::max(3.0, ctx.values.number("cellSize"));
    const int mode = ctx.values.choice("cellColor");
    const double edge = ctx.values.number("edgeWidth") / 100.0 * size / 2;
    const double bevel = ctx.values.number("bevel") / 100.0;
    const double light = ctx.values.number("lightAngle") * kPi / 180;
    const C lead = ctx.values.color("leadColor");
    const std::uint32_t seed = ctx.values.seed("seed");
    for (int y = ctx.rect.top(); y < ctx.rect.bottom(); ++y) {
        for (int x = ctx.rect.left(); x < ctx.rect.right(); ++x) {
            Cell s{};
            double d1 = 0, d2 = 0;
            nearestTwo(x + 0.5, y + 0.5, size, seed, s, d1, d2);
            const double border = (d2 - d1) / 2; // distance to the cell border
            if (border < edge) {
                C out = lead;
                out.a = ctx.src.at(x, y).a;
                ctx.dst.at(x, y) = out;
                continue;
            }
            C base;
            if (mode == 0) { // average around the cell center
                Accum acc;
                const int r = int(size / 4);
                for (int k = -r; k <= r; k += std::max(1, r / 2)) {
                    for (int l = -r; l <= r; l += std::max(1, r / 2)) {
                        acc.add(clampedAt(ctx.src, int(s.x) + l, int(s.y) + k), 1);
                    }
                }
                base = acc.result();
            } else {
                base = clampedAt(ctx.src, int(s.x), int(s.y));
            }
            // Bevel: light/dark near the border depending on the direction to the light
            const double t = std::clamp(1 - (border - edge) / (size * 0.15 + 1e-6), 0.0, 1.0) * bevel;
            const double dirX = (x + 0.5 - s.x) / std::max(1e-6, d1), dirY = (y + 0.5 - s.y) / std::max(1e-6, d1);
            const double shade = (dirX * std::cos(light) - dirY * std::sin(light)) * t * 90;
            ctx.dst.at(x, y) = {clamp8(base.b + shade), clamp8(base.g + shade), clamp8(base.r + shade), ctx.src.at(x, y).a};
        }
    }
}

// --- Linocut: hatch lines whose width follows the darkness -----------------------------------
void linocut(const RenderContext& ctx) {
    const int mode = ctx.values.choice("lineMode");
    const double a = ctx.values.number("angle") * kPi / 180;
    const double spacing = std::max(2.0, ctx.values.number("spacing"));
    const double contrast = ctx.values.number("contrast");
    const double gamma = std::max(0.05, ctx.values.number("gamma"));
    const double rough = ctx.values.number("roughness") / 100.0;
    const std::uint32_t seed = ctx.values.seed("seed");
    const C ink = ctx.values.color("ink"), paper = ctx.values.color("paper");
    const core::PointF c{ctx.env.bounds.x + ctx.env.bounds.width / 2.0, ctx.env.bounds.y + ctx.env.bounds.height / 2.0};
    for (int y = ctx.rect.top(); y < ctx.rect.bottom(); ++y) {
        for (int x = ctx.rect.left(); x < ctx.rect.right(); ++x) {
            const C px = ctx.src.at(x, y);
            double l = luma(px) / 255.0;
            l = std::clamp((l - 0.5) * contrast + 0.5, 0.0, 1.0);
            l = std::pow(l, 1 / gamma);
            const double dx = x + 0.5 - c.x, dy = y + 0.5 - c.y;
            double u = mode == 1 ? std::hypot(dx, dy) : dx * std::sin(a) + dy * std::cos(a);
            u += fbm(x / 12.0, y / 12.0, 3, 0.5, seed) * rough * spacing;
            const double f = std::abs(u / spacing - std::floor(u / spacing) - 0.5) * 2; // 0 center … 1 edge
            const bool inked = f > l;
            C out = inked ? ink : paper;
            out.a = px.a;
            ctx.dst.at(x, y) = out;
        }
    }
}

// --- Mosaic: tiles with grout and bevel ------------------------------------------------------
void mosaic(const RenderContext& ctx) {
    const int shape = ctx.values.choice("shape");
    const double size = std::max(3.0, ctx.values.number("tileSize"));
    const double bevel = ctx.values.number("bevel") / 100.0;
    const double grout = ctx.values.number("grout");
    const C groutColor = ctx.values.color("groutColor");
    const double brightness = ctx.values.number("brightness") * 2.55;
    const double saturation = ctx.values.number("saturation") / 100.0;
    const std::uint32_t seed = ctx.values.seed("seed");
    for (int y = ctx.rect.top(); y < ctx.rect.bottom(); ++y) {
        for (int x = ctx.rect.left(); x < ctx.rect.right(); ++x) {
            const double px = x + 0.5, py = y + 0.5;
            double cx = 0, cy = 0, border = 0;
            if (shape == 1) { // hexagon (offset rows)
                const double h = size * std::sqrt(3.0) / 2;
                const int row = int(std::floor(py / h));
                const double off = (row & 1) ? size / 2 : 0;
                const int col = int(std::floor((px - off) / size));
                cx = (col + 0.5) * size + off;
                cy = (row + 0.5) * h;
                border = std::min({size / 2 - std::abs(px - cx), h / 2 - std::abs(py - cy)});
            } else if (shape == 2) { // circle
                cx = (std::floor(px / size) + 0.5) * size;
                cy = (std::floor(py / size) + 0.5) * size;
                border = size / 2 - std::hypot(px - cx, py - cy);
            } else { // square with slight offset
                const int i = int(std::floor(px / size)), j = int(std::floor(py / size));
                cx = (i + 0.5) * size;
                cy = (j + 0.5) * size;
                border = std::min(size / 2 - std::abs(px - cx), size / 2 - std::abs(py - cy));
                border -= hashNoise(i, j, seed) * grout * 0.5;
            }
            const C src = ctx.src.at(x, y);
            if (border < grout / 2) {
                C g = groutColor;
                g.a = src.a;
                ctx.dst.at(x, y) = g;
                continue;
            }
            C base = clampedAt(ctx.src, int(cx), int(cy));
            const double l = luma(base);
            auto adj = [&](double v) { return l + (v - l) * saturation + brightness; };
            const double shade = std::clamp(1 - (border - grout / 2) / (size * 0.2), 0.0, 1.0) * bevel *
                                 ((px - cx) + (py - cy) < 0 ? 60.0 : -60.0);
            ctx.dst.at(x, y) = {clamp8(adj(base.b) + shade), clamp8(adj(base.g) + shade), clamp8(adj(base.r) + shade), src.a};
        }
    }
}

// --- Oil Painting: most frequent brightness level within the brush area ---------------------
void oilPainting(const RenderContext& ctx) {
    const int r = std::max(1, ctx.values.integer("brushSize") / 2);
    const double granularity = ctx.values.number("granularity");
    const int levels = std::clamp(int(std::lround(8 + (1 - granularity) * 56)), 4, 64);
    const bool square = ctx.values.choice("kernel") == 1;
    std::vector<int> count(static_cast<std::size_t>(levels));
    std::vector<std::array<double, 4>> sum(static_cast<std::size_t>(levels));
    for (int y = ctx.rect.top(); y < ctx.rect.bottom(); ++y) {
        if (ctx.cancelled()) {
            return;
        }
        for (int x = ctx.rect.left(); x < ctx.rect.right(); ++x) {
            std::fill(count.begin(), count.end(), 0);
            std::fill(sum.begin(), sum.end(), std::array<double, 4>{0, 0, 0, 0});
            for (int dy = -r; dy <= r; ++dy) {
                for (int dx = -r; dx <= r; ++dx) {
                    if (!square && dx * dx + dy * dy > r * r) {
                        continue;
                    }
                    const C p = clampedAt(ctx.src, x + dx, y + dy);
                    const int bin = luma(p) * (levels - 1) / 255;
                    ++count[std::size_t(bin)];
                    auto& s = sum[std::size_t(bin)];
                    s[0] += p.b;
                    s[1] += p.g;
                    s[2] += p.r;
                    s[3] += p.a;
                }
            }
            const auto best = std::size_t(std::max_element(count.begin(), count.end()) - count.begin());
            const double n = std::max(1, count[best]);
            ctx.dst.at(x, y) = {clamp8(sum[best][0] / n), clamp8(sum[best][1] / n), clamp8(sum[best][2] / n),
                                clamp8(sum[best][3] / n)};
        }
    }
}

// --- Pointillism: colored dots on a background ----------------------------------------------
void pointillism(const RenderContext& ctx) {
    const double cell = std::max(2.0, ctx.values.number("cellSize"));
    const double radius = cell * ctx.values.number("fill") / 100.0 / 2;
    const double tone = ctx.values.number("tone") / 100.0;
    const double scatter = ctx.values.number("scatter") / 100.0;
    const double colorScatter = ctx.values.number("colorScatter") / 100.0;
    const C background = ctx.values.color("background");
    const std::uint32_t seed = ctx.values.seed("seed");
    const int reach = int(std::ceil(radius / cell)) + 1;
    for (int y = ctx.rect.top(); y < ctx.rect.bottom(); ++y) {
        for (int x = ctx.rect.left(); x < ctx.rect.right(); ++x) {
            const double px = x + 0.5, py = y + 0.5;
            const int gx = int(std::floor(px / cell)), gy = int(std::floor(py / cell));
            C out = background;
            double topKey = -1;
            for (int j = -reach; j <= reach; ++j) {
                for (int i = -reach; i <= reach; ++i) {
                    const int cx = gx + i, cy = gy + j;
                    const double sx = (cx + 0.5 + (hashNoise(cx, cy, seed) - 0.5) * scatter) * cell;
                    const double sy = (cy + 0.5 + (hashNoise(cx, cy, seed + 1) - 0.5) * scatter) * cell;
                    const C base = clampedAt(ctx.src, int(sx), int(sy));
                    // dark areas: larger dots (tone reproduction)
                    const double rr = radius * (1 - tone * 0.3 * luma(base) / 255.0);
                    if (std::hypot(px - sx, py - sy) > rr) {
                        continue;
                    }
                    const double key = hashNoise(cx, cy, seed + 2);
                    if (key > topKey) {
                        topKey = key;
                        auto jitter = [&](int v, std::uint32_t k) {
                            return clamp8(v + (hashNoise(cx, cy, seed + k) - 0.5) * 255 * colorScatter);
                        };
                        out = {jitter(base.b, 3), jitter(base.g, 4), jitter(base.r, 5), base.a};
                    }
                }
            }
            ctx.dst.at(x, y) = out;
        }
    }
}

// --- Ink Sketch: ink outlines plus lightened coloring -----------------------------------------
void inkSketch(const RenderContext& ctx) {
    const double outline = ctx.values.number("outline") / 100.0;
    const double coloring = ctx.values.number("coloring") / 100.0;
    const double threshold = (1 - outline) * 120 + 8;
    for (int y = ctx.rect.top(); y < ctx.rect.bottom(); ++y) {
        for (int x = ctx.rect.left(); x < ctx.rect.right(); ++x) {
            auto l = [&](int dx, int dy) { return double(luma(clampedAt(ctx.src, x + dx, y + dy))); };
            const double gx = l(1, -1) + 2 * l(1, 0) + l(1, 1) - l(-1, -1) - 2 * l(-1, 0) - l(-1, 1);
            const double gy = l(-1, 1) + 2 * l(0, 1) + l(1, 1) - l(-1, -1) - 2 * l(0, -1) - l(1, -1);
            const double edge = std::hypot(gx, gy) / 4;
            const C c = ctx.src.at(x, y);
            const double gray = luma(c);
            auto tint = [&](int v) { return 255 - (255 - (gray + (v - gray) * coloring)) * 0.6; };
            double r = tint(c.r), g = tint(c.g), b = tint(c.b);
            const double inkAmount = std::clamp((edge - threshold) / 30, 0.0, 1.0);
            r *= 1 - inkAmount;
            g *= 1 - inkAmount;
            b *= 1 - inkAmount;
            ctx.dst.at(x, y) = {clamp8(b), clamp8(g), clamp8(r), c.a};
        }
    }
}

} // namespace

void registerArtisticEffects(EffectRegistry& r) {
    const std::string art = "Artistic";
    r.add(std::make_unique<SimpleEffect>(
        effectInfo("pencil-sketch", "FX-ART-03", "Pencil Sketch", art),
        PropertySchema{Property::real("thickness", "Pencil tip size", 1, 20, 2, 2), Property::real("range", "Range", -20, 20, 0, 1)},
        pencil, pencilPrepare));
    r.add(std::make_unique<SimpleEffect>(
        effectInfo("stained-glass", "FX-ART-04", "Stained Glass", art),
        PropertySchema{Property::integer("cellSize", "Cell size", 3, 200, 20),
                       Property::choice("cellColor", "Cell color", {"Average", "Center"}, 0),
                       Property::integer("edgeWidth", "Edge width %", 0, 50, 15), Property::integer("bevel", "Bevel depth", 0, 100, 50),
                       Property::angle("lightAngle", "Light angle", 135), Property::color("leadColor", "Lead color", C::black()),
                       Property::seed("seed")},
        stainedGlass));
    r.add(std::make_unique<SimpleEffect>(
        effectInfo("linocut", "FX-ART-05", "Linocut", art),
        PropertySchema{Property::choice("lineMode", "Line mode", {"Parallel", "Concentric"}, 0).inTab("Linocut"),
                       Property::angle("angle", "Angle", 45).inTab("Linocut"),
                       Property::real("spacing", "Line spacing", 2, 64, 8, 1).inTab("Linocut"),
                       Property::real("contrast", "Contrast", 0, 4, 1, 2).inTab("Linocut"),
                       Property::real("gamma", "Gamma", 0.1, 4, 1, 2).inTab("Linocut"),
                       Property::integer("roughness", "Roughness", 0, 100, 20).inTab("Linocut"),
                       Property::seed("seed").inTab("Linocut"),
                       Property::color("ink", "Color", C::black()).inTab("Colors"),
                       Property::color("paper", "Paper", C::white()).inTab("Colors")},
        linocut));
    r.add(std::make_unique<SimpleEffect>(
        effectInfo("mosaic", "FX-ART-06", "Mosaic", art),
        PropertySchema{Property::choice("shape", "Tile shape", {"Square", "Hexagon", "Circle"}, 0).inTab("Mosaic"),
                       Property::integer("tileSize", "Tile size", 3, 200, 24).inTab("Mosaic"),
                       Property::integer("bevel", "Bevel depth", 0, 100, 20).inTab("Mosaic"),
                       Property::integer("grout", "Grout width", 0, 50, 4).inTab("Mosaic"),
                       Property::color("groutColor", "Grout color", C::fromRgba(128, 128, 128)).inTab("Mosaic"),
                       Property::seed("seed").inTab("Mosaic"),
                       Property::integer("brightness", "Brightness", -100, 100, 0).inTab("Adjustments"),
                       Property::integer("saturation", "Saturation", 0, 200, 100).inTab("Adjustments")},
        mosaic));
    r.add(std::make_unique<SimpleEffect>(
        effectInfo("oil-painting", "FX-ART-02", "Oil Painting", art),
        PropertySchema{Property::integer("brushSize", "Brush size", 1, 50, 10),
                       Property::real("granularity", "Coarseness", 0, 1, 0.2, 2),
                       Property::choice("kernel", "Kernel shape", {"Circle", "Square"}, 0)},
        oilPainting));
    r.add(std::make_unique<SimpleEffect>(
        effectInfo("pointillism", "FX-ART-07", "Pointillism", art),
        PropertySchema{Property::integer("cellSize", "Cell size", 2, 100, 12), Property::integer("fill", "Cell fill %", 10, 300, 141),
                       Property::integer("tone", "Tone reproduction", 0, 100, 100),
                       Property::integer("scatter", "Placement scatter", 0, 100, 100),
                       Property::integer("colorScatter", "Color scatter", 0, 100, 25),
                       Property::color("background", "Background color", C::white(), true), Property::seed("seed")},
        pointillism));
    r.add(std::make_unique<SimpleEffect>(
        effectInfo("ink-sketch", "FX-ART-08", "Ink Sketch", art),
        PropertySchema{Property::integer("outline", "Ink outline", 0, 99, 50),
                       Property::integer("coloring", "Coloring", 0, 100, 50)},
        inkSketch));
}

} // namespace zen::effects
