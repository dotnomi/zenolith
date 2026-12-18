// SPDX-License-Identifier: GPL-3.0-or-later
// Effects ▸ Photo, Noise, Object, Stylize. Matching against the original ⚠︎.
#include <zen/core/Compositor.h>
#include <zen/effects/EffectKit.h>

#include <numbers>

namespace zen::effects {
namespace {

constexpr double kPi = std::numbers::pi;

using V = PropertyValues;
using C = core::ColorBgra;

// --- Preparation: blurred copy of the area -------------------------------------------------
SimpleEffect::PrepareFn blurPrepare(std::function<double(const V&)> radius) {
    return [radius](const core::ImageBuffer& src, const V& v, const EffectEnvironment& env) {
        auto out = std::make_shared<PreparedImage>();
        out->image = blurredCopy(src, radius(v), env.bounds);
        return std::shared_ptr<const void>(out);
    };
}
const core::ImageBuffer& prepared(const RenderContext& ctx) {
    return static_cast<const PreparedImage*>(ctx.prepared)->image;
}

template <typename Fn>
void eachPixel(const RenderContext& ctx, Fn&& fn) {
    for (int y = ctx.rect.top(); y < ctx.rect.bottom(); ++y) {
        if (ctx.cancelled()) {
            return;
        }
        for (int x = ctx.rect.left(); x < ctx.rect.right(); ++x) {
            ctx.dst.at(x, y) = fn(x, y, ctx.src.at(x, y));
        }
    }
}

double screen(double a, double b) { return 255 - (255 - a) * (255 - b) / 255; }

// ============================== Photo ========================================================

void straighten(const RenderContext& ctx) {
    const double a = ctx.values.number("angle") * kPi / 180;
    const core::Rect& b = ctx.env.bounds;
    const double w = b.width, h = b.height;
    const double ca = std::abs(std::cos(a)), sa = std::abs(std::sin(a));
    // enlarge far enough that no empty corners appear
    const double scale = std::max((w * ca + h * sa) / w, (w * sa + h * ca) / h);
    const double cx = b.x + w / 2, cy = b.y + h / 2;
    const double cs = std::cos(a) / scale, sn = std::sin(a) / scale;
    const auto mode = core::Interpolation(std::clamp(ctx.values.choice("interpolation"), 0, 2));
    eachPixel(ctx, [&](int x, int y, C) {
        const double dx = x + 0.5 - cx, dy = y + 0.5 - cy;
        const double u = cx + dx * cs - dy * sn;
        const double v = cy + dx * sn + dy * cs;
        return core::sample(ctx.src, std::clamp(u, 0.5, ctx.src.width() - 0.5), std::clamp(v, 0.5, ctx.src.height() - 0.5),
                            mode);
    });
}

void glow(const RenderContext& ctx) {
    const auto& blur = prepared(ctx);
    const double bright = ctx.values.number("brightness") * 2.55;
    const double contrast = ctx.values.number("contrast") / 100.0;
    const double factor = contrast >= 0 ? 1 / std::max(0.01, 1 - contrast) : 1 + contrast;
    eachPixel(ctx, [&](int x, int y, C c) {
        const C g = blur.at(x, y);
        auto ch = [&](int o, int bl) {
            const double adj = std::clamp((bl - 127.5) * factor + 127.5 + bright, 0.0, 255.0);
            return clamp8(screen(o, adj));
        };
        return C{ch(c.b, g.b), ch(c.g, g.g), ch(c.r, g.r), c.a};
    });
}

void portrait(const RenderContext& ctx) {
    const auto& blur = prepared(ctx);
    const double light = ctx.values.number("lighting") * 2;
    const double warmth = ctx.values.number("warmth") / 100.0;
    eachPixel(ctx, [&](int x, int y, C c) {
        const C g = blur.at(x, y);
        double r = (c.r + g.r) / 2.0 + light, gg = (c.g + g.g) / 2.0 + light, b = (c.b + g.b) / 2.0 + light;
        // Warmth: mix toward sepia
        const double l = 0.299 * r + 0.587 * gg + 0.114 * b;
        r += (l * 1.07 + 20 - r) * warmth;
        gg += (l * 0.95 - gg) * warmth * 0.5;
        b += (l * 0.78 - 10 - b) * warmth;
        return C{clamp8(b), clamp8(gg), clamp8(r), c.a};
    });
}

void redEye(const RenderContext& ctx) {
    const double strength = ctx.values.number("strength") / 100.0;
    const double tolerance = ctx.values.number("tolerance") / 100.0;
    eachPixel(ctx, [&](int, int, C c) {
        // only clearly red pixels (red well above green and blue); yellow/orange stay
        const double redness = (c.r - std::max(c.g, c.b)) / 255.0;
        const double floor = (1 - tolerance) * 0.4 + 0.05;
        if (redness <= floor) {
            return c;
        }
        const double t = strength * std::clamp((redness - floor) * 4, 0.0, 1.0);
        return C{c.b, c.g, clamp8(c.r + ((c.g + c.b) / 2.0 - c.r) * t), c.a};
    });
}

void sharpen(const RenderContext& ctx) {
    const auto& blur = prepared(ctx);
    const double amount = ctx.values.number("amount") / 2.0;
    const double threshold = ctx.values.number("threshold") * 255;
    eachPixel(ctx, [&](int x, int y, C c) {
        const C g = blur.at(x, y);
        auto ch = [&](int o, int bl) {
            const double d = o - bl;
            return std::abs(d) < threshold ? std::uint8_t(o) : clamp8(o + d * amount);
        };
        return C{ch(c.b, g.b), ch(c.g, g.g), ch(c.r, g.r), c.a};
    });
}

void vignette(const RenderContext& ctx) {
    const core::PointF c = panCenter(ctx, "center");
    const double radius = std::max(0.01, ctx.values.number("radius"));
    const double strength = ctx.values.number("strength");
    const core::Rect& b = ctx.env.bounds;
    const double half = std::hypot(b.width, b.height) / 2;
    eachPixel(ctx, [&](int x, int y, C px) {
        const double t = std::hypot(x + 0.5 - c.x, y + 0.5 - c.y) / (2 * radius * half);
        const double s = std::clamp(t, 0.0, 1.0);
        const double f = 1 - strength * s * s * (3 - 2 * s);
        return C{linearToSrgb(srgbToLinear(px.b) * f), linearToSrgb(srgbToLinear(px.g) * f),
                 linearToSrgb(srgbToLinear(px.r) * f), px.a};
    });
}

// ============================== Noise ========================================================

void addNoise(const RenderContext& ctx) {
    const double intensity = ctx.values.number("intensity") / 100.0;
    const double sat = ctx.values.number("saturation") / 100.0;
    const double coverage = ctx.values.number("coverage") / 100.0;
    const std::uint32_t seed = ctx.values.seed("seed");
    eachPixel(ctx, [&](int x, int y, C c) {
        if (hashNoise(x, y, seed) >= coverage) {
            return c;
        }
        // approximately normally distributed: sum of three uniform distributions
        auto gauss = [&](std::uint32_t k) {
            return (hashNoise(x, y, seed + k) + hashNoise(x, y, seed + k + 7) + hashNoise(x, y, seed + k + 13) - 1.5) / 1.5;
        };
        const double l = gauss(1) * intensity * 128;
        const double cr = gauss(31) * intensity * 64 * sat;
        const double cg = gauss(61) * intensity * 64 * sat;
        const double cb = gauss(91) * intensity * 64 * sat;
        return C{clamp8(c.b + l + cb), clamp8(c.g + l + cg), clamp8(c.r + l + cr), c.a};
    });
}

void reduceNoise(const RenderContext& ctx) {
    const auto& blur = prepared(ctx);
    const double strength = ctx.values.number("strength");
    eachPixel(ctx, [&](int x, int y, C c) {
        const C g = blur.at(x, y);
        const double diff = (std::abs(c.r - g.r) + std::abs(c.g - g.g) + std::abs(c.b - g.b)) / 3.0;
        // strongly smooth small deviations (noise), preserve edges
        const double w = strength * std::exp(-diff / (8 + 40 * strength));
        return C{clamp8(c.b + (g.b - c.b) * w), clamp8(c.g + (g.g - c.g) * w), clamp8(c.r + (g.r - c.r) * w), c.a};
    });
}

// ============================== Object =======================================================

void dropShadow(const RenderContext& ctx) {
    const auto& blur = prepared(ctx);
    const double a = ctx.values.number("angle") * kPi / 180;
    const double dist = ctx.values.number("distance");
    const double dx = std::cos(a) * dist, dy = -std::sin(a) * dist;
    const double coverage = ctx.values.number("opacity");
    const C color = ctx.values.color("color");
    const bool onlyShadow = ctx.values.flag("shadowOnly");
    eachPixel(ctx, [&](int x, int y, C c) {
        const C s = sampleEdge(blur, x + 0.5 - dx, y + 0.5 - dy, EdgeBehavior::Transparent, {});
        C shadow = color;
        shadow.a = clamp8(s.a * coverage * color.a / 255.0);
        if (onlyShadow) {
            return shadow;
        }
        C out = shadow;
        core::blendNormal(&out, &c, 1, 255);
        return out;
    });
}

// ============================== Stylize ======================================================

void emboss(const RenderContext& ctx, bool relief) {
    const double a = ctx.values.number("angle") * kPi / 180;
    const double dx = std::cos(a), dy = -std::sin(a);
    eachPixel(ctx, [&](int x, int y, C c) {
        const C p = sampleEdge(ctx.src, x + 0.5 + dx, y + 0.5 + dy, EdgeBehavior::Clamp, {});
        const C n = sampleEdge(ctx.src, x + 0.5 - dx, y + 0.5 - dy, EdgeBehavior::Clamp, {});
        if (!relief) {
            const auto v = clamp8(128 + (luma(p) - luma(n)) * 2.0);
            return C{v, v, v, c.a};
        }
        const double d = (luma(p) - luma(n)) * 1.0;
        return C{clamp8(c.b + d), clamp8(c.g + d), clamp8(c.r + d), c.a};
    });
}

void edgeDetect(const RenderContext& ctx) {
    const core::ImageBuffer& src = ctx.prepared ? prepared(ctx) : ctx.src;
    const double strength = ctx.values.number("strength") * 4;
    const int algo = ctx.values.choice("algorithm");
    const bool overlay = ctx.values.flag("overlay");
    // Sobel, Prewitt, Scharr
    const double side[] = {2, 1, 10.0 / 3.0};
    const double k = side[std::clamp(algo, 0, 2)];
    const double norm = 2 + k;
    eachPixel(ctx, [&](int x, int y, C c) {
        auto at = [&](int ox, int oy) { return clampedAt(src, x + ox, y + oy); };
        double out[3];
        for (int ch = 0; ch < 3; ++ch) {
            auto v = [&](int ox, int oy) {
                const C p = at(ox, oy);
                return double(ch == 0 ? p.b : ch == 1 ? p.g : p.r);
            };
            const double gx = (v(1, -1) + k * v(1, 0) + v(1, 1) - v(-1, -1) - k * v(-1, 0) - v(-1, 1)) / norm;
            const double gy = (v(-1, 1) + k * v(0, 1) + v(1, 1) - v(-1, -1) - k * v(0, -1) - v(1, -1)) / norm;
            out[ch] = std::hypot(gx, gy) * strength;
        }
        if (overlay) {
            return C{clamp8(c.b + out[0]), clamp8(c.g + out[1]), clamp8(c.r + out[2]), c.a};
        }
        return C{clamp8(out[0]), clamp8(out[1]), clamp8(out[2]), c.a};
    });
}

void halftone(const RenderContext& ctx) {
    const int pattern = ctx.values.choice("pattern");
    const bool mono = ctx.values.flag("monochrome");
    const double cell = std::max(2.0, ctx.values.number("cellSize"));
    const double angle = ctx.values.number("angle") * kPi / 180;
    const double blackGen = ctx.values.number("blackGeneration") / 100.0;
    const double soft = ctx.values.number("softness") / 100.0;
    const int q = std::clamp(ctx.values.integer("quality"), 1, 5);
    // screen angle per ink (C, M, Y, K)
    const double inkAngles[4] = {15, 75, 0, 45};
    auto coverage = [&](double px, double py, double ink, double a) {
        const double ca = std::cos(a), sa = std::sin(a);
        const double u = (px * ca + py * sa) / cell, v = (-px * sa + py * ca) / cell;
        const double fu = u - std::floor(u) - 0.5, fv = v - std::floor(v) - 0.5;
        double d = 0;
        switch (pattern) {
        case 1: d = std::abs(fv) * 2; break;                        // lines
        case 2: d = std::max(std::abs(fu), std::abs(fv)) * 2; break; // squares
        default: d = std::hypot(fu, fv) * 2; break;
        }
        const double edge = pattern == 0 ? std::sqrt(ink) * std::numbers::sqrt2 : ink;
        const double w = 0.02 + soft * 0.5;
        return std::clamp((edge - d) / w + 0.5, 0.0, 1.0);
    };
    eachPixel(ctx, [&](int x, int y, C c) {
        double acc[4] = {0, 0, 0, 0};
        const double r = c.r / 255.0, g = c.g / 255.0, b = c.b / 255.0;
        double k = 1 - std::max({r, g, b});
        double inks[4];
        if (mono) {
            inks[0] = inks[1] = inks[2] = 0;
            inks[3] = 1 - luma(c) / 255.0;
        } else {
            k *= blackGen;
            const double denom = std::max(1e-6, 1 - k);
            inks[0] = std::clamp((1 - r - k) / denom, 0.0, 1.0);
            inks[1] = std::clamp((1 - g - k) / denom, 0.0, 1.0);
            inks[2] = std::clamp((1 - b - k) / denom, 0.0, 1.0);
            inks[3] = k;
        }
        for (int sy = 0; sy < q; ++sy) {
            for (int sx = 0; sx < q; ++sx) {
                const double px = x + (sx + 0.5) / q, py = y + (sy + 0.5) / q;
                for (int i = 0; i < 4; ++i) {
                    if (inks[i] > 0) {
                        acc[i] += coverage(px, py, inks[i], angle + (mono ? 0 : (inkAngles[i] - 45) * kPi / 180));
                    }
                }
            }
        }
        for (double& v : acc) {
            v /= q * q;
        }
        const double rr = (1 - acc[0]) * (1 - acc[3]), gg = (1 - acc[1]) * (1 - acc[3]), bb = (1 - acc[2]) * (1 - acc[3]);
        return C{clamp8(bb * 255), clamp8(gg * 255), clamp8(rr * 255), c.a};
    });
}

void outline(const RenderContext& ctx) {
    const int r = std::max(1, ctx.values.integer("thickness"));
    const double intensity = ctx.values.number("intensity");
    // widen dark lines: low percentile within the circle
    const double percentile = (100 - intensity) / 2;
    std::vector<int> spans;
    for (int dy = -r; dy <= r; ++dy) {
        spans.push_back(int(std::sqrt(double(r * r - dy * dy) + 0.5)));
    }
    eachPixel(ctx, [&](int x, int y, C) {
        std::array<int, 256> hb{}, hg{}, hr{};
        int n = 0;
        int alphaMax = 0;
        for (int dy = -r; dy <= r; ++dy) {
            const int s = spans[std::size_t(dy + r)];
            for (int dx = -s; dx <= s; ++dx) {
                const C p = clampedAt(ctx.src, x + dx, y + dy);
                ++hb[p.b];
                ++hg[p.g];
                ++hr[p.r];
                alphaMax = std::max(alphaMax, int(p.a));
                ++n;
            }
        }
        const int target = std::clamp(int(percentile / 100 * (n - 1)), 0, n - 1);
        auto pick = [target](const std::array<int, 256>& h) {
            int acc = 0;
            for (int i = 0; i < 256; ++i) {
                acc += h[std::size_t(i)];
                if (acc > target) {
                    return std::uint8_t(i);
                }
            }
            return std::uint8_t(255);
        };
        return C{pick(hb), pick(hg), pick(hr), std::uint8_t(alphaMax)};
    });
}

std::shared_ptr<const void> edgePrepare(const core::ImageBuffer& src, const V& v, const EffectEnvironment& env) {
    if (v.number("blur") <= 0) {
        return nullptr;
    }
    auto out = std::make_shared<PreparedImage>();
    out->image = blurredCopy(src, v.number("blur") * 10, env.bounds);
    return out;
}

} // namespace

void registerPhotoEffects(EffectRegistry& r) {
    const std::string photo = "Photo", noise = "Noise", object = "Object", stylize = "Stylize";
    // Photo
    r.add(std::make_unique<SimpleEffect>(
        effectInfo("straighten", "FX-PHOTO-06", "Straighten", photo),
        PropertySchema{[] {
                           Property p = Property::angle("angle", "Angle", 0);
                           p.minimum = -45;
                           p.maximum = 45;
                           return p;
                       }(),
                       Property::choice("interpolation", "Interpolation", {"Nearest Neighbor", "Bilinear", "Bicubic"}, 2)},
        straighten));
    r.add(std::make_unique<SimpleEffect>(
        effectInfo("glow", "FX-PHOTO-01", "Glow", photo),
        PropertySchema{Property::integer("radius", "Radius", 1, 20, 6),
                       Property::integer("brightness", "Brightness", -100, 100, 10),
                       Property::integer("contrast", "Contrast", -100, 100, 10)},
        glow, blurPrepare([](const V& v) { return v.number("radius") * 2; })));
    r.add(std::make_unique<SimpleEffect>(
        effectInfo("portrait", "FX-PHOTO-04", "Soften Portrait", photo),
        PropertySchema{Property::integer("softness", "Softness", 0, 10, 5),
                       Property::integer("lighting", "Lighting", -20, 20, 0),
                       Property::integer("warmth", "Warmth", 0, 20, 10)},
        portrait, blurPrepare([](const V& v) { return v.number("softness") * 1.5; })));
    r.add(std::make_unique<SimpleEffect>(
        effectInfo("red-eye", "FX-PHOTO-02", "Red Eye Removal", photo),
        PropertySchema{Property::integer("tolerance", "Tolerance", 0, 100, 70),
                       Property::integer("strength", "Strength", 0, 100, 90),
                       Property::note("Hint: For best results, first use a selection tool to select each eye.")},
        redEye));
    r.add(std::make_unique<SimpleEffect>(
        effectInfo("sharpen", "FX-PHOTO-03", "Sharpen", photo),
        PropertySchema{Property::real("amount", "Strength", 0, 20, 2, 2), Property::real("threshold", "Threshold", 0, 1, 0, 2)},
        sharpen, blurPrepare([](const V&) { return 2.0; })));
    r.add(std::make_unique<SimpleEffect>(
        effectInfo("vignette", "FX-PHOTO-05", "Vignette", photo),
        PropertySchema{Property::pan("center", "Middle"), Property::real("radius", "Radius", 0.1, 4, 0.5, 2),
                       Property::real("strength", "Strength", 0, 1, 1, 2)},
        vignette));
    // Noise
    r.add(std::make_unique<SimpleEffect>(
        effectInfo("add-noise", "FX-NOISE-01", "Add Noise", noise),
        PropertySchema{Property::integer("intensity", "Intensity", 0, 100, 64),
                       Property::integer("saturation", "Saturation", 0, 400, 100),
                       Property::real("coverage", "Coverage", 0, 100, 100, 2),
                       Property::seed("seed", "Reseed")},
        addNoise));
    r.add(std::make_unique<SimpleEffect>(
        effectInfo("reduce-noise", "FX-NOISE-03", "Reduce Noise", noise),
        PropertySchema{Property::integer("radius", "Radius", 0, 200, 10), Property::real("strength", "Strength", 0, 1, 0.4, 2)},
        reduceNoise, blurPrepare([](const V& v) { return v.number("radius") / 3.0; })));
    // Object
    r.add(std::make_unique<SimpleEffect>(
        effectInfo("drop-shadow", "FX-OBJ-02", "Drop Shadow", object),
        PropertySchema{Property::real("radius", "Shadow radius", 0, 100, 10, 1),
                       Property::real("distance", "Distance", 0, 100, 10, 1), Property::angle("angle", "Angle", -45),
                       Property::real("opacity", "Coverage", 0, 1, 0.75, 2),
                       Property::color("color", "Color", C::black(), true),
                       Property::flag("shadowOnly", "Shadow only", false),
                       Property::note("The shadow is created from the layer's pixels; intended for objects on a transparent background.")},
        dropShadow, blurPrepare([](const V& v) { return v.number("radius"); })));
    // Stylize
    r.add(std::make_unique<SimpleEffect>(effectInfo("emboss", "FX-STYL-02", "Emboss", stylize),
                                         PropertySchema{Property::angle("angle", "Angle", 0)},
                                         [](const RenderContext& ctx) { emboss(ctx, false); }));
    r.add(std::make_unique<SimpleEffect>(effectInfo("relief", "FX-STYL-04", "Engrave", stylize),
                                         PropertySchema{Property::angle("angle", "Angle", 45)},
                                         [](const RenderContext& ctx) { emboss(ctx, true); }));
    r.add(std::make_unique<SimpleEffect>(
        effectInfo("halftone", "FX-STYL-05", "Halftone", stylize),
        PropertySchema{Property::choice("pattern", "Pattern", {"Dots", "Lines", "Squares"}, 0),
                       Property::flag("monochrome", "Monochrome", false),
                       Property::real("cellSize", "Cell size", 2, 100, 8, 2), Property::angle("angle", "Angle", 0),
                       Property::integer("blackGeneration", "Black generation", 0, 100, 75),
                       Property::integer("softness", "Softness", 0, 100, 0), Property::integer("quality", "Quality", 1, 5, 4)},
        halftone));
    r.add(std::make_unique<SimpleEffect>(
        effectInfo("edge-detect", "FX-STYL-01", "Edge Detect", stylize),
        PropertySchema{Property::real("strength", "Strength", 0, 1, 0.5, 2), Property::real("blur", "Smudge", 0, 1, 0, 2),
                       Property::choice("algorithm", "Algorithm", {"Sobel", "Prewitt", "Scharr"}, 0),
                       Property::flag("overlay", "Overlay edges", false)},
        edgeDetect, edgePrepare));
    r.add(std::make_unique<SimpleEffect>(
        effectInfo("outline", "FX-STYL-03", "Outline", stylize),
        PropertySchema{Property::integer("thickness", "Line width", 1, 200, 3),
                       Property::integer("intensity", "Intensity", 0, 100, 50), Property::integer("quality", "Quality", 1, 8, 8)},
        outline));
}

} // namespace zen::effects
