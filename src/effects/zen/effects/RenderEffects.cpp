// SPDX-License-Identifier: GPL-3.0-or-later
// Effects ▸ Render and ▸ Color. Own formulas; matching against the original ⚠︎.
#include <zen/effects/EffectKit.h>

#include <numbers>
#include <unordered_map>

namespace zen::effects {
namespace {

constexpr double kPi = std::numbers::pi;
using C = core::ColorBgra;

C mix(C a, C b, double t) {
    t = std::clamp(t, 0.0, 1.0);
    return {clamp8(a.b + (b.b - a.b) * t), clamp8(a.g + (b.g - a.g) * t), clamp8(a.r + (b.r - a.r) * t),
            clamp8(a.a + (b.a - a.a) * t)};
}

/// Gradient for fractals (own palette).
C fractalColor(double t) {
    const double r = 0.5 + 0.5 * std::cos(2 * kPi * (t + 0.0));
    const double g = 0.5 + 0.5 * std::cos(2 * kPi * (t + 0.33));
    const double b = 0.5 + 0.5 * std::cos(2 * kPi * (t + 0.67));
    return C{clamp8(b * 255), clamp8(g * 255), clamp8(r * 255), 255};
}

template <typename Fn>
void renderPixels(const RenderContext& ctx, int quality, Fn&& fn) {
    const int q = std::clamp(quality, 1, 5);
    const int blend = ctx.values.choice("blend");
    for (int y = ctx.rect.top(); y < ctx.rect.bottom(); ++y) {
        if (ctx.cancelled()) {
            return;
        }
        for (int x = ctx.rect.left(); x < ctx.rect.right(); ++x) {
            Accum acc;
            for (int sy = 0; sy < q; ++sy) {
                for (int sx = 0; sx < q; ++sx) {
                    acc.add(fn(x + (sx + 0.5) / q, y + (sy + 0.5) / q), 1);
                }
            }
            blendInto(ctx, blend, x, y, acc.result());
        }
    }
}

void julia(const RenderContext& ctx) {
    const double factor = ctx.values.number("factor");
    const double zoom = std::max(0.01, ctx.values.number("zoom"));
    const double a = ctx.values.number("angle") * kPi / 180;
    const core::Rect& b = ctx.env.bounds;
    const double cx = b.x + b.width / 2.0, cy = b.y + b.height / 2.0;
    const double scale = 3.0 / (std::min(b.width, b.height) * zoom);
    renderPixels(ctx, ctx.values.integer("quality"), [&](double x, double y) {
        double u = (x - cx) * scale, v = (y - cy) * scale;
        const double ru = u * std::cos(a) - v * std::sin(a), rv = u * std::sin(a) + v * std::cos(a);
        double zr = ru, zi = rv;
        const double cr = -0.70176 , ci = -0.3842;
        int i = 0;
        const int maxIter = 64;
        for (; i < maxIter && zr * zr + zi * zi < 4 * factor; ++i) {
            const double t = zr * zr - zi * zi + cr;
            zi = 2 * zr * zi + ci;
            zr = t;
        }
        if (i == maxIter) {
            return C::transparent();
        }
        const double smooth = i + 1 - std::log2(std::max(1.0, std::log(zr * zr + zi * zi)));
        C c = fractalColor(smooth / 24.0);
        c.a = clamp8(std::min(1.0, smooth / 8.0) * 255);
        return c;
    });
}

void mandelbrot(const RenderContext& ctx) {
    const double factor = ctx.values.number("factor");
    const double zoom = std::max(0.01, ctx.values.number("zoom"));
    const double a = ctx.values.number("angle") * kPi / 180;
    const bool invert = ctx.values.flag("invert");
    const core::Rect& b = ctx.env.bounds;
    const double cx = b.x + b.width / 2.0, cy = b.y + b.height / 2.0;
    const double scale = 30.0 / (std::min(b.width, b.height) * zoom);
    renderPixels(ctx, ctx.values.integer("quality"), [&](double x, double y) {
        const double u = (x - cx) * scale, v = (y - cy) * scale;
        const double cr = u * std::cos(a) - v * std::sin(a) - 0.5, ci = u * std::sin(a) + v * std::cos(a);
        double zr = 0, zi = 0;
        int i = 0;
        const int maxIter = 96;
        for (; i < maxIter && zr * zr + zi * zi < 4 * std::max(0.25, factor); ++i) {
            const double t = zr * zr - zi * zi + cr;
            zi = 2 * zr * zi + ci;
            zr = t;
        }
        C c = i == maxIter ? C::black() : fractalColor(i / 32.0 + 0.6);
        if (invert) {
            c = {std::uint8_t(255 - c.b), std::uint8_t(255 - c.g), std::uint8_t(255 - c.r), c.a};
        }
        return c;
    });
}

void turbulence(const RenderContext& ctx) {
    const int octaves = ctx.values.integer("octaves");
    const double period = std::max(1.0, ctx.values.number("period"));
    const double size = std::max(1.0, ctx.values.number("size"));
    const int kind = ctx.values.choice("noise");
    const std::uint32_t seed = ctx.values.seed("seed");
    const C c1 = ctx.env.primary, c2 = ctx.env.secondary;
    const int blend = ctx.values.choice("blend");
    for (int y = ctx.rect.top(); y < ctx.rect.bottom(); ++y) {
        for (int x = ctx.rect.left(); x < ctx.rect.right(); ++x) {
            const double u = x / period * (4096.0 / size), v = y / period * (4096.0 / size);
            double n = fbm(u, v, octaves, 0.5, seed, kind == 0);
            n = kind == 0 ? n * 1.6 : (n + 1) / 2;
            blendInto(ctx, blend, x, y, mix(c1, c2, n));
        }
    }
}

void clouds(const RenderContext& ctx) {
    const double scale = std::max(2.0, ctx.values.number("scale"));
    const double roughness = ctx.values.number("roughness");
    const std::uint32_t seed = ctx.values.seed("seed");
    const C c1 = ctx.values.color("color1"), c2 = ctx.values.color("color2");
    const int blend = ctx.values.choice("blend");
    const int octaves = std::clamp(int(std::log2(scale)) + 1, 1, 12);
    for (int y = ctx.rect.top(); y < ctx.rect.bottom(); ++y) {
        for (int x = ctx.rect.left(); x < ctx.rect.right(); ++x) {
            const double n = fbm(x / scale, y / scale, octaves, roughness, seed);
            blendInto(ctx, blend, x, y, mix(c1, c2, (n * 1.4 + 1) / 2));
        }
    }
}

// ============================== Color ========================================================

double bayer(int n, int x, int y) {
    // recursive Bayer matrix of size n (2, 4, 8, 16)
    int v = 0;
    for (int bit = 1; bit < n; bit *= 2) {
        const int bx = (x & bit) ? 1 : 0, by = (y & bit) ? 1 : 0;
        v = v * 4 + ((bx ^ by) << 1 | by);
    }
    // lowest bit first: M(2n) = 4·M(n) + D(block) – values 0 … n²−1
    return (v + 0.5) / (n * n);
}

void orderedDither(const RenderContext& ctx) {
    const int matrix = ctx.values.choice("matrix");
    const int levels = std::max(2, ctx.values.integer("levels"));
    const double strength = ctx.values.number("strength") / 100.0;
    const std::uint32_t seed = ctx.values.seed("seed");
    const int sizes[] = {2, 4, 8, 16};
    for (int y = ctx.rect.top(); y < ctx.rect.bottom(); ++y) {
        for (int x = ctx.rect.left(); x < ctx.rect.right(); ++x) {
            const C c = ctx.src.at(x, y);
            const double t = matrix < 4 ? bayer(sizes[matrix], x, y) : hashNoise(x, y, seed);
            auto q = [&](int v) {
                const double s = v / 255.0 * (levels - 1) + (t - 0.5) * strength;
                return clamp8(std::round(std::clamp(s, 0.0, double(levels - 1))) * 255.0 / (levels - 1));
            };
            ctx.dst.at(x, y) = {q(c.b), q(c.g), q(c.r), c.a};
        }
    }
}

/// Median-cut palette from the pixels of the area.
std::vector<C> medianCut(std::vector<C> px, int colors) {
    struct Box {
        std::size_t begin, end;
    };
    std::vector<Box> boxes = {{0, px.size()}};
    while (int(boxes.size()) < colors) {
        // split the largest range
        int best = -1, bestRange = 0, bestCh = 0;
        for (std::size_t i = 0; i < boxes.size(); ++i) {
            if (boxes[i].end - boxes[i].begin < 2) {
                continue;
            }
            int lo[3] = {255, 255, 255}, hi[3] = {0, 0, 0};
            for (std::size_t k = boxes[i].begin; k < boxes[i].end; ++k) {
                const int v[3] = {px[k].b, px[k].g, px[k].r};
                for (int ch = 0; ch < 3; ++ch) {
                    lo[ch] = std::min(lo[ch], v[ch]);
                    hi[ch] = std::max(hi[ch], v[ch]);
                }
            }
            for (int ch = 0; ch < 3; ++ch) {
                if (hi[ch] - lo[ch] > bestRange) {
                    bestRange = hi[ch] - lo[ch];
                    best = int(i);
                    bestCh = ch;
                }
            }
        }
        if (best < 0) {
            break;
        }
        Box box = boxes[std::size_t(best)];
        auto key = [bestCh](C c) { return bestCh == 0 ? c.b : bestCh == 1 ? c.g : c.r; };
        const std::size_t mid = (box.begin + box.end) / 2;
        std::nth_element(px.begin() + std::ptrdiff_t(box.begin), px.begin() + std::ptrdiff_t(mid),
                         px.begin() + std::ptrdiff_t(box.end), [&](C a, C b) { return key(a) < key(b); });
        boxes[std::size_t(best)] = {box.begin, mid};
        boxes.push_back({mid, box.end});
    }
    std::vector<C> palette;
    for (const Box& b : boxes) {
        double s[3] = {0, 0, 0};
        for (std::size_t k = b.begin; k < b.end; ++k) {
            s[0] += px[k].b;
            s[1] += px[k].g;
            s[2] += px[k].r;
        }
        const double n = double(std::max<std::size_t>(1, b.end - b.begin));
        palette.push_back({clamp8(s[0] / n), clamp8(s[1] / n), clamp8(s[2] / n), 255});
    }
    return palette;
}

std::shared_ptr<const void> quantizePrepare(const core::ImageBuffer& src, const PropertyValues& v,
                                            const EffectEnvironment& env) {
    const int colors = std::clamp(v.integer("colors"), 2, 256);
    const double dither = v.number("dither") / 8.0;
    const int alphaThreshold = v.integer("alphaThreshold");
    const core::Rect& b = env.bounds;
    std::vector<C> px;
    const int step = std::max(1, int(std::sqrt(double(b.width) * b.height / 250000.0)));
    for (int y = b.top(); y < b.bottom(); y += step) {
        for (int x = b.left(); x < b.right(); x += step) {
            if (src.at(x, y).a >= alphaThreshold) {
                px.push_back(src.at(x, y));
            }
        }
    }
    const std::vector<C> palette = px.empty() ? std::vector<C>{C::black()} : medianCut(px, colors);
    auto out = std::make_shared<PreparedImage>();
    out->image = src;
    std::unordered_map<std::uint32_t, std::size_t> cache;
    // Floyd–Steinberg across the area (sequential)
    std::vector<double> err(std::size_t(b.width + 2) * 2 * 3, 0.0);
    auto e = [&](int row, int x, int ch) -> double& {
        return err[(std::size_t(row & 1) * std::size_t(b.width + 2) + std::size_t(x + 1)) * 3 + std::size_t(ch)];
    };
    for (int y = b.top(); y < b.bottom(); ++y) {
        const int row = y - b.y;
        for (int x = 0; x < b.width + 2; ++x) {
            for (int ch = 0; ch < 3; ++ch) {
                e(row + 1, x - 1, ch) = 0;
            }
        }
        for (int i = 0; i < b.width; ++i) {
            const int x = b.x + i;
            const C c = src.at(x, y);
            if (c.a < alphaThreshold) {
                out->image.at(x, y) = C::transparent();
                continue;
            }
            const double want[3] = {c.b + e(row, i, 0), c.g + e(row, i, 1), c.r + e(row, i, 2)};
            const std::uint32_t key = (std::uint32_t(clamp8(want[0])) << 16) | (std::uint32_t(clamp8(want[1])) << 8) |
                                      clamp8(want[2]);
            const C* best = &palette.front();
            if (auto hit = cache.find(key); hit != cache.end()) {
                best = &palette[hit->second];
            } else {
                double bestD = 1e300;
                for (const C& p : palette) {
                    const double d = (want[0] - p.b) * (want[0] - p.b) + (want[1] - p.g) * (want[1] - p.g) +
                                     (want[2] - p.r) * (want[2] - p.r);
                    if (d < bestD) {
                        bestD = d;
                        best = &p;
                    }
                }
                cache.emplace(key, std::size_t(best - palette.data()));
            }
            out->image.at(x, y) = {best->b, best->g, best->r, 255};
            const double got[3] = {double(best->b), double(best->g), double(best->r)};
            for (int ch = 0; ch < 3; ++ch) {
                const double q = (want[ch] - got[ch]) * dither;
                e(row, i + 1, ch) += q * 7 / 16;
                e(row + 1, i - 1, ch) += q * 3 / 16;
                e(row + 1, i, ch) += q * 5 / 16;
                e(row + 1, i + 1, ch) += q * 1 / 16;
            }
        }
    }
    return out;
}

} // namespace

void registerRenderEffects(EffectRegistry& r) {
    const std::string render = "Render", color = "Color";
    auto blend = [](int def) { return Property::choice("blend", "Blend mode", blendChoices(), def); };
    r.add(std::make_unique<SimpleEffect>(
        effectInfo("julia", "FX-REND-02", "Julia Fractal", render),
        PropertySchema{Property::real("factor", "Factor", 1, 10, 4, 2), Property::real("zoom", "Zoom In", 0.1, 50, 1, 2),
                       Property::angle("angle", "Angle", 0), Property::integer("quality", "Quality", 1, 5, 2), blend(0)},
        julia));
    r.add(std::make_unique<SimpleEffect>(
        effectInfo("mandelbrot", "FX-REND-03", "Mandelbrot Fractal", render),
        PropertySchema{Property::real("factor", "Factor", 1, 10, 1, 2), Property::real("zoom", "Zoom In", 0.1, 50, 10, 2),
                       Property::angle("angle", "Angle", 0), Property::integer("quality", "Quality", 1, 5, 2),
                       Property::flag("invert", "Invert Colors", false), blend(0)},
        mandelbrot));
    r.add(std::make_unique<SimpleEffect>(
        effectInfo("turbulence", "FX-REND-05", "Turbulence", render),
        PropertySchema{Property::integer("octaves", "Octaves", 1, 12, 4), Property::real("period", "Period", 1, 1000, 100, 2),
                       Property::integer("size", "Size", 16, 16384, 4096),
                       Property::choice("noise", "Noise", {"Turbulence", "Perlin"}, 0), Property::seed("seed"), blend(1)},
        turbulence));
    r.add(std::make_unique<SimpleEffect>(
        effectInfo("clouds", "FX-REND-01", "Clouds", render),
        PropertySchema{Property::integer("scale", "Scale", 2, 1000, 250).inTab("Clouds"),
                       Property::real("roughness", "Roughness", 0, 1, 0.5, 2).inTab("Clouds"),
                       blend(1).inTab("Clouds"), Property::seed("seed").inTab("Clouds"),
                       Property::color("color1", "Color 1", C::black(), true).inTab("Colors"),
                       Property::color("color2", "Color 2", C::white(), true).inTab("Colors")},
        clouds));
    r.add(std::make_unique<SimpleEffect>(
        effectInfo("ordered-dither", "FX-COL-01", "Ordered Dithering", color),
        PropertySchema{Property::choice("matrix", "Matrix", {"Bayer 2x2", "Bayer 4x4", "Bayer 8x8", "Bayer 16x16", "Random"}, 2),
                       Property::integer("levels", "Levels", 2, 16, 4), Property::integer("strength", "Strength", 0, 100, 100),
                       Property::seed("seed")},
        orderedDither));
    r.add(std::make_unique<SimpleEffect>(
        effectInfo("quantize", "FX-COL-02", "Quantize / Dither", color),
        PropertySchema{Property::choice("algorithm", "Algorithm", {"Octree", "Median Cut"}, 0),
                       Property::integer("colors", "Colors", 2, 256, 256), Property::integer("dither", "Dithering level", 0, 8, 7),
                       Property::integer("alphaThreshold", "Transparency threshold", 0, 255, 128),
                       Property::note("Reduces the colors as when saving as GIF or 8-bit PNG.")},
        copyPrepared, quantizePrepare));
}

} // namespace zen::effects
