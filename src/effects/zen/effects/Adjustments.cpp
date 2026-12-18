// SPDX-License-Identifier: GPL-3.0-or-later
// "Adjustments" menu. Formulas follow common definitions; matching against the
// original via golden tests is still pending ⚠︎.
#include <zen/effects/Effect.h>
#include <zen/effects/PixelMath.h>

#include <functional>

namespace zen::effects {
namespace {

constexpr const char* kAdjust = "Adjustments";

/// Adjustment that converts each pixel on its own.
class PixelAdjustment : public Effect {
public:
    using Prepare = std::function<std::shared_ptr<const void>(const core::ImageBuffer&, const PropertyValues&,
                                                              const EffectEnvironment&)>;
    using PixelFn = std::function<core::ColorBgra(core::ColorBgra, const PropertyValues&, const void*)>;

    PixelAdjustment(EffectInfo info, PropertySchema schema, PixelFn fn, Prepare prepare = {})
        : m_info(std::move(info)), m_schema(std::move(schema)), m_fn(std::move(fn)), m_prepare(std::move(prepare)) {}

    [[nodiscard]] EffectInfo info() const override { return m_info; }
    [[nodiscard]] PropertySchema schema() const override { return m_schema; }
    [[nodiscard]] std::shared_ptr<const void> prepare(const core::ImageBuffer& src, const PropertyValues& values,
                                                      const EffectEnvironment& env) const override {
        return m_prepare ? m_prepare(src, values, env) : nullptr;
    }
    void render(const RenderContext& ctx) const override {
        for (int y = ctx.rect.top(); y < ctx.rect.bottom(); ++y) {
            const core::ColorBgra* s = ctx.src.row(y);
            core::ColorBgra* d = ctx.dst.row(y);
            for (int x = ctx.rect.left(); x < ctx.rect.right(); ++x) {
                d[x] = m_fn(s[x], ctx.values, ctx.prepared);
            }
        }
    }

private:
    EffectInfo m_info;
    PropertySchema m_schema;
    PixelFn m_fn;
    Prepare m_prepare;
};

EffectInfo adj(std::string id, std::string inv, std::string name, bool dialog, std::string shortcut) {
    return EffectInfo{std::move(id), std::move(inv), std::move(name), kAdjust, dialog, std::move(shortcut), {}};
}

struct Luts {
    Lut b{}, g{}, r{}, a{};
    [[nodiscard]] core::ColorBgra apply(core::ColorBgra c) const { return {b[c.b], g[c.g], r[c.r], a[c.a]}; }
};

Lut identityLut() { return makeLut([](double v) { return v; }); }

// --- Auto-Level: stretch the 0.5 % percentiles of each channel to 0 … 255 -------------------
std::shared_ptr<const void> prepareAutoLevel(const core::ImageBuffer& src, const PropertyValues& /*values*/,
                                             const EffectEnvironment& env) {
    std::array<std::array<std::uint64_t, 256>, 3> hist{};
    std::uint64_t count = 0;
    for (int y = env.bounds.top(); y < env.bounds.bottom(); ++y) {
        for (int x = env.bounds.left(); x < env.bounds.right(); ++x) {
            const core::ColorBgra c = src.at(x, y);
            if (c.a == 0) {
                continue;
            }
            ++hist[0][c.b];
            ++hist[1][c.g];
            ++hist[2][c.r];
            ++count;
        }
    }
    auto luts = std::make_shared<Luts>();
    luts->a = identityLut();
    Lut* out[3] = {&luts->b, &luts->g, &luts->r};
    for (int ch = 0; ch < 3; ++ch) {
        const std::uint64_t clip = count / 200;
        int lo = 0, hi = 255;
        std::uint64_t acc = 0;
        while (lo < 255 && acc + hist[ch][std::size_t(lo)] <= clip) {
            acc += hist[ch][std::size_t(lo++)];
        }
        acc = 0;
        while (hi > 0 && acc + hist[ch][std::size_t(hi)] <= clip) {
            acc += hist[ch][std::size_t(hi--)];
        }
        if (hi <= lo) {
            *out[ch] = identityLut();
            continue;
        }
        *out[ch] = makeLut([lo, hi](double v) { return (v - lo) * 255.0 / (hi - lo); });
    }
    return luts;
}

// --- Brightness / Contrast ------------------------------------------------------------------
std::shared_ptr<const void> prepareBrightnessContrast(const core::ImageBuffer&, const PropertyValues& v,
                                                      const EffectEnvironment&) {
    const double brightness = v.number("brightness");
    const double contrast = std::clamp(v.number("contrast"), -100.0, 99.0);
    const double factor = contrast >= 0 ? 100.0 / (100.0 - contrast) : (100.0 + contrast) / 100.0;
    auto luts = std::make_shared<Luts>();
    luts->b = makeLut([&](double c) { return (c - 127.5) * factor + 127.5 + brightness * 2.55; });
    luts->g = luts->b;
    luts->r = luts->b;
    luts->a = identityLut();
    return luts;
}

// --- Posterize -----------------------------------------------------------------------------
Lut posterizeLut(int levels) {
    levels = std::clamp(levels, 2, 64);
    return makeLut([levels](double v) {
        const double step = 255.0 / (levels - 1);
        return std::round(v / 255.0 * (levels - 1)) * step;
    });
}
std::shared_ptr<const void> preparePosterize(const core::ImageBuffer&, const PropertyValues& v,
                                             const EffectEnvironment&) {
    auto luts = std::make_shared<Luts>();
    luts->r = v.flag("useRed") ? posterizeLut(v.integer("red")) : identityLut();
    luts->g = v.flag("useGreen") ? posterizeLut(v.integer("green")) : identityLut();
    luts->b = v.flag("useBlue") ? posterizeLut(v.integer("blue")) : identityLut();
    luts->a = v.flag("useAlpha") ? posterizeLut(v.integer("alpha")) : identityLut();
    return luts;
}

// --- Exposure: exposure values in linear light ----------------------------------------------
std::shared_ptr<const void> prepareExposure(const core::ImageBuffer&, const PropertyValues& v,
                                            const EffectEnvironment&) {
    const double gain = std::pow(2.0, v.number("exposure"));
    auto luts = std::make_shared<Luts>();
    for (int i = 0; i < 256; ++i) {
        luts->b[std::size_t(i)] = linearToSrgb(srgbToLinear(std::uint8_t(i)) * gain);
    }
    luts->g = luts->b;
    luts->r = luts->b;
    luts->a = identityLut();
    return luts;
}

// --- Temperature / Tint ---------------------------------------------------------------------
std::shared_ptr<const void> prepareTemperature(const core::ImageBuffer&, const PropertyValues& v,
                                               const EffectEnvironment&) {
    const double t = v.number("temperature") / 100.0;
    const double tint = v.number("tint") / 100.0;
    // Per-channel gain in linear light: warm = more red, less blue; tint + = green ⚠︎
    const double gr = std::pow(2.0, 0.6 * t - 0.25 * tint);
    const double gg = std::pow(2.0, 0.5 * tint);
    const double gb = std::pow(2.0, -0.6 * t - 0.25 * tint);
    auto luts = std::make_shared<Luts>();
    for (int i = 0; i < 256; ++i) {
        const double lin = srgbToLinear(std::uint8_t(i));
        luts->r[std::size_t(i)] = linearToSrgb(lin * gr);
        luts->g[std::size_t(i)] = linearToSrgb(lin * gg);
        luts->b[std::size_t(i)] = linearToSrgb(lin * gb);
    }
    luts->a = identityLut();
    return luts;
}

// --- Hue / Saturation -----------------------------------------------------------------------
core::ColorBgra hueSaturation(core::ColorBgra c, const PropertyValues& v, const void* /*prep*/) {
    const double hue = v.number("hue");
    const double sat = v.number("saturation") / 100.0;
    const double light = v.number("lightness") / 100.0;
    // Rotate the hue on the HSV wheel; scale saturation around the brightness (luma) so that
    // saturation 0 gives the same gray as "Black and White" ⚠︎
    core::ColorBgra out = c;
    if (hue != 0) {
        Hsv hsv = toHsv(c);
        hsv.h += hue;
        out = fromHsv(hsv, c.a);
    }
    const double l = luma(out);
    double r = l + (out.r - l) * sat, g = l + (out.g - l) * sat, b = l + (out.b - l) * sat;
    if (light > 0) {
        r += (255 - r) * light;
        g += (255 - g) * light;
        b += (255 - b) * light;
    } else if (light < 0) {
        r *= 1 + light;
        g *= 1 + light;
        b *= 1 + light;
    }
    return {clamp8(b), clamp8(g), clamp8(r), c.a};
}

// --- Sepia ----------------------------------------------------------------------------------
core::ColorBgra sepia(core::ColorBgra c, const PropertyValues& v, const void* /*prep*/) {
    const double k = v.number("intensity") / 100.0;
    const double gray = luma(c);
    // Gray → sepia tone; intensity mixes between gray (0) and full sepia (100) ⚠︎
    const double tr = std::min(255.0, gray * 1.07 + 20 * k);
    const double tg = gray * 0.95 + 4 * k;
    const double tb = gray * 0.78 - 10 * k;
    const double sr = gray + (tr - gray) * (0.5 + k);
    const double sg = gray + (tg - gray) * (0.5 + k);
    const double sb = gray + (tb - gray) * (0.5 + k);
    return {clamp8(sb), clamp8(sg), clamp8(sr), c.a};
}

// --- Levels: list "levels" = per channel B,G,R: inLow, inHigh, outLow, outHigh, gamma -------
std::shared_ptr<const void> prepareLevels(const core::ImageBuffer&, const PropertyValues& v,
                                          const EffectEnvironment&) {
    const std::vector<double>& p = v.list("levels");
    auto luts = std::make_shared<Luts>();
    Lut* out[3] = {&luts->b, &luts->g, &luts->r};
    for (int ch = 0; ch < 3; ++ch) {
        const std::size_t o = std::size_t(ch) * 5;
        const double inLow = p.size() >= o + 5 ? p[o] : 0;
        const double inHigh = p.size() >= o + 5 ? p[o + 1] : 255;
        const double outLow = p.size() >= o + 5 ? p[o + 2] : 0;
        const double outHigh = p.size() >= o + 5 ? p[o + 3] : 255;
        const double gamma = p.size() >= o + 5 ? std::max(0.01, p[o + 4]) : 1;
        *out[ch] = makeLut([=](double x) {
            const double t = std::clamp((x - inLow) / std::max(1.0, inHigh - inLow), 0.0, 1.0);
            return outLow + std::pow(t, 1.0 / gamma) * (outHigh - outLow);
        });
    }
    luts->a = identityLut();
    return luts;
}

core::ColorBgra applyLuts(core::ColorBgra c, const PropertyValues& /*v*/, const void* prep) {
    return static_cast<const Luts*>(prep)->apply(c);
}

} // namespace

// --- Curves: monotone cubic interpolation through control points (0 … 255) -----------------
Lut curveLut(const std::vector<double>& xy) {
    std::vector<std::pair<double, double>> pts;
    for (std::size_t i = 0; i + 1 < xy.size(); i += 2) {
        pts.emplace_back(xy[i], xy[i + 1]);
    }
    if (pts.size() < 2) {
        return identityLut();
    }
    std::sort(pts.begin(), pts.end());
    const std::size_t n = pts.size();
    std::vector<double> m(n), d(n - 1);
    for (std::size_t i = 0; i + 1 < n; ++i) {
        const double dx = std::max(1e-6, pts[i + 1].first - pts[i].first);
        d[i] = (pts[i + 1].second - pts[i].second) / dx;
    }
    m[0] = d[0];
    m[n - 1] = d[n - 2];
    for (std::size_t i = 1; i + 1 < n; ++i) {
        m[i] = (d[i - 1] * d[i] <= 0) ? 0 : (d[i - 1] + d[i]) / 2;
    }
    for (std::size_t i = 0; i + 1 < n; ++i) { // Fritsch–Carlson
        if (d[i] == 0) {
            m[i] = m[i + 1] = 0;
            continue;
        }
        const double a = m[i] / d[i];
        const double b = m[i + 1] / d[i];
        const double s = a * a + b * b;
        if (s > 9) {
            const double t = 3 / std::sqrt(s);
            m[i] = t * a * d[i];
            m[i + 1] = t * b * d[i];
        }
    }
    return makeLut([&](double x) {
        if (x <= pts.front().first) {
            return pts.front().second;
        }
        if (x >= pts.back().first) {
            return pts.back().second;
        }
        std::size_t i = 0;
        while (i + 2 < n && x > pts[i + 1].first) {
            ++i;
        }
        const double h = std::max(1e-6, pts[i + 1].first - pts[i].first);
        const double t = (x - pts[i].first) / h;
        const double t2 = t * t, t3 = t2 * t;
        return (2 * t3 - 3 * t2 + 1) * pts[i].second + (t3 - 2 * t2 + t) * h * m[i] +
               (-2 * t3 + 3 * t2) * pts[i + 1].second + (t3 - t2) * h * m[i + 1];
    });
}

namespace {

/// Curves: "mode" 0 = luminosity (list "luminosity"), 1 = RGB (lists "red", "green", "blue").
class CurvesEffect : public Effect {
public:
    [[nodiscard]] EffectInfo info() const override {
        return adj("curves", "ADJ-04", "Curves", true, "Ctrl+Shift+M");
    }
    [[nodiscard]] PropertySchema schema() const override {
        return {Property::choice("mode", "Transfer Map", {"Luminosity", "RGB"}, 0)};
    }
    [[nodiscard]] std::shared_ptr<const void> prepare(const core::ImageBuffer&, const PropertyValues& v,
                                                      const EffectEnvironment&) const override {
        auto luts = std::make_shared<Luts>();
        if (v.choice("mode") == 0) {
            luts->a = curveLut(v.list("luminosity"));
        } else {
            luts->r = curveLut(v.list("red"));
            luts->g = curveLut(v.list("green"));
            luts->b = curveLut(v.list("blue"));
        }
        return luts;
    }
    void render(const RenderContext& ctx) const override {
        const auto& luts = *static_cast<const Luts*>(ctx.prepared);
        const bool lum = ctx.values.choice("mode") == 0;
        for (int y = ctx.rect.top(); y < ctx.rect.bottom(); ++y) {
            for (int x = ctx.rect.left(); x < ctx.rect.right(); ++x) {
                const core::ColorBgra c = ctx.src.at(x, y);
                if (lum) {
                    // Luminosity: brightness through the curve, shift the color components ⚠︎
                    const int l = luma(c);
                    const int d = luts.a[std::size_t(l)] - l;
                    ctx.dst.at(x, y) = {clamp8i(c.b + d), clamp8i(c.g + d), clamp8i(c.r + d), c.a};
                } else {
                    ctx.dst.at(x, y) = {luts.b[c.b], luts.g[c.g], luts.r[c.r], c.a};
                }
            }
        }
    }
};

/// Highlights / Shadows: local brightness (Gaussian, radius) controls brightening the shadows and
/// darkening the highlights; clarity raises the local contrast ⚠︎.
class ShadowsHighlightsEffect : public Effect {
public:
    [[nodiscard]] EffectInfo info() const override {
        return adj("shadows-highlights", "ADJ-12", "Highlights / Shadows", true, {});
    }
    [[nodiscard]] PropertySchema schema() const override {
        return {Property::integer("highlights", "Highlights", -100, 100, 0),
                Property::integer("shadows", "Shadows", -100, 100, 0),
                Property::integer("clarity", "Clarity", -100, 100, 0),
                Property::real("radius", "Radius", 0.25, 100, 1.25, 2).log()};
    }
    [[nodiscard]] std::shared_ptr<const void> prepare(const core::ImageBuffer& src, const PropertyValues& v,
                                                      const EffectEnvironment& env) const override {
        // Blurred brightness over the selection area plus margin
        const std::vector<float> k = gaussianKernel(v.number("radius") * 8);
        const int r = int(k.size() / 2);
        const core::Rect area = core::Rect{env.bounds.x - r, env.bounds.y - r, env.bounds.width + 2 * r,
                                           env.bounds.height + 2 * r}
                                    .intersected(core::Rect::fromSize(src.size));
        auto out = std::make_shared<std::pair<core::Rect, std::vector<float>>>();
        out->first = area;
        std::vector<float> tmp(std::size_t(area.width) * std::size_t(area.height));
        out->second.resize(tmp.size());
        for (int y = 0; y < area.height; ++y) {
            for (int x = 0; x < area.width; ++x) {
                float s = 0;
                for (int i = -r; i <= r; ++i) {
                    s += k[std::size_t(i + r)] * float(luma(clampedAt(src, area.x + x + i, area.y + y)));
                }
                tmp[std::size_t(y) * std::size_t(area.width) + std::size_t(x)] = s;
            }
        }
        for (int y = 0; y < area.height; ++y) {
            for (int x = 0; x < area.width; ++x) {
                float s = 0;
                for (int i = -r; i <= r; ++i) {
                    const int yy = std::clamp(y + i, 0, area.height - 1);
                    s += k[std::size_t(i + r)] * tmp[std::size_t(yy) * std::size_t(area.width) + std::size_t(x)];
                }
                out->second[std::size_t(y) * std::size_t(area.width) + std::size_t(x)] = s / 255.0F;
            }
        }
        return out;
    }
    void render(const RenderContext& ctx) const override {
        const auto& [area, blur] = *static_cast<const std::pair<core::Rect, std::vector<float>>*>(ctx.prepared);
        const double hi = ctx.values.number("highlights") / 100.0;
        const double sh = ctx.values.number("shadows") / 100.0;
        const double cl = ctx.values.number("clarity") / 100.0;
        for (int y = ctx.rect.top(); y < ctx.rect.bottom(); ++y) {
            for (int x = ctx.rect.left(); x < ctx.rect.right(); ++x) {
                const core::ColorBgra c = ctx.src.at(x, y);
                const double local =
                    blur[std::size_t(y - area.y) * std::size_t(area.width) + std::size_t(x - area.x)];
                const double l = luma(c) / 255.0;
                const double shadowW = (1 - local) * (1 - local);
                const double highW = local * local;
                double target = l + sh * shadowW * (1 - l) * 0.8 - hi * highW * l * 0.8;
                target += cl * (l - local) * 0.8;
                const double gain = l > 1e-3 ? target / l : 1.0;
                const double add = l > 1e-3 ? 0.0 : target * 255;
                ctx.dst.at(x, y) = {clamp8(c.b * gain + add), clamp8(c.g * gain + add), clamp8(c.r * gain + add), c.a};
            }
        }
    }
};

} // namespace

void registerAdjustments(EffectRegistry& r) {
    r.add(std::make_unique<PixelAdjustment>(
        adj("invert-alpha", "ADJ-10", "Invert Alpha", false, "Ctrl+Alt+I"), PropertySchema{},
        [](core::ColorBgra c, const PropertyValues&, const void*) {
            return core::ColorBgra{c.b, c.g, c.r, std::uint8_t(255 - c.a)};
        }));
    r.add(std::make_unique<PixelAdjustment>(adj("auto-level", "ADJ-01", "Auto-Level", false, "Ctrl+Shift+L"),
                                            PropertySchema{}, applyLuts, prepareAutoLevel));
    r.add(std::make_unique<PixelAdjustment>(adj("exposure", "ADJ-11", "Exposure", true, {}),
                                            PropertySchema{Property::real("exposure", "", -5, 5, 0, 2)}, applyLuts,
                                            prepareExposure));
    r.add(std::make_unique<PixelAdjustment>(
        adj("invert-colors", "ADJ-06", "Invert Colors", false, "Ctrl+Shift+I"), PropertySchema{},
        [](core::ColorBgra c, const PropertyValues&, const void*) {
            return core::ColorBgra{std::uint8_t(255 - c.b), std::uint8_t(255 - c.g), std::uint8_t(255 - c.r), c.a};
        }));
    r.add(std::make_unique<PixelAdjustment>(
        adj("hue-saturation", "ADJ-05", "Hue / Saturation", true, "Ctrl+Shift+U"),
        PropertySchema{Property::integer("hue", "Hue", -180, 180, 0).styled(SliderStyle::Hue),
                       Property::integer("saturation", "Saturation", 0, 200, 100).styled(SliderStyle::Saturation),
                       Property::integer("lightness", "Brightness", -100, 100, 0).styled(SliderStyle::Lightness)},
        hueSaturation));
    r.add(std::make_unique<PixelAdjustment>(
        adj("brightness-contrast", "ADJ-03", "Brightness / Contrast", true, "Ctrl+Shift+T"),
        PropertySchema{Property::integer("brightness", "Brightness", -100, 100, 0),
                       Property::integer("contrast", "Contrast", -100, 100, 0)},
        applyLuts, prepareBrightnessContrast));
    r.add(std::make_unique<CurvesEffect>());
    r.add(std::make_unique<ShadowsHighlightsEffect>());
    r.add(std::make_unique<PixelAdjustment>(
        adj("black-and-white", "ADJ-02", "Black and White", false, "Ctrl+Shift+G"), PropertySchema{},
        [](core::ColorBgra c, const PropertyValues&, const void*) {
            const auto l = std::uint8_t(luma(c));
            return core::ColorBgra{l, l, l, c.a};
        }));
    r.add(std::make_unique<PixelAdjustment>(adj("sepia", "ADJ-09", "Sepia", true, "Ctrl+Shift+E"),
                                            PropertySchema{Property::integer("intensity", "Intensity", 0, 100, 50)},
                                            sepia));
    r.add(std::make_unique<PixelAdjustment>(
        adj("temperature-tint", "ADJ-13", "Temperature / Tint", true, {}),
        PropertySchema{Property::integer("temperature", "Temperature", -100, 100, 0).styled(SliderStyle::Temperature),
                       Property::integer("tint", "Tint", -100, 100, 0).styled(SliderStyle::Tint)},
        applyLuts, prepareTemperature));
    r.add(std::make_unique<PixelAdjustment>(
        adj("posterize", "ADJ-08", "Posterize", true, "Ctrl+Shift+P"),
        PropertySchema{Property::flag("useRed", "Red", true), Property::integer("red", "Red", 2, 64, 16).enabledWhen("useRed"),
                       Property::flag("useGreen", "Green", true),
                       Property::integer("green", "Green", 2, 64, 16).enabledWhen("useGreen"),
                       Property::flag("useBlue", "Blue", true),
                       Property::integer("blue", "Blue", 2, 64, 16).enabledWhen("useBlue"),
                       Property::flag("useAlpha", "Alpha", false),
                       Property::integer("alpha", "Alpha", 2, 64, 16).enabledWhen("useAlpha"),
                       Property::flag("linked", "Linked", true)},
        applyLuts, preparePosterize));
    r.add(std::make_unique<PixelAdjustment>(adj("levels", "ADJ-07", "Levels", true, "Ctrl+L"),
                                            PropertySchema{}, applyLuts, prepareLevels));
}

} // namespace zen::effects
