// SPDX-License-Identifier: GPL-3.0-or-later
// Effects ▸ Blurs. Matching against the original ⚠︎.
#include <zen/effects/Effect.h>
#include <zen/effects/EffectKit.h>

#include <numbers>

namespace zen::effects {
namespace {

constexpr const char* kBlur = "Blurs";

EffectInfo blur(std::string id, std::string inv, std::string name) {
    return EffectInfo{std::move(id), std::move(inv), std::move(name), kBlur, true, {}, {}};
}

/// Separable convolution blur (Gaussian or box). For each band, computes the horizontal
/// convolution for the required rows and then the vertical one, premultiplied.
void separableBlur(const RenderContext& ctx, const std::vector<float>& k, double gammaBoost) {
    const int r = int(k.size() / 2);
    const core::Rect& rc = ctx.rect;
    const int top = std::max(0, rc.top() - r);
    const int bottom = std::min(ctx.src.height(), rc.bottom() + r);
    const int w = rc.width;
    const double gamma = 1.0 + gammaBoost;
    std::array<float, 256> toLin{};
    for (int i = 0; i < 256; ++i) {
        toLin[std::size_t(i)] = float(std::pow(i / 255.0, gamma));
    }
    struct P {
        float b, g, r, a;
    };
    std::vector<P> rows(std::size_t(bottom - top) * std::size_t(w));
    for (int y = top; y < bottom; ++y) {
        if (ctx.cancelled()) {
            return;
        }
        const core::ColorBgra* s = ctx.src.row(y);
        for (int x = 0; x < w; ++x) {
            P acc{0, 0, 0, 0};
            for (int i = -r; i <= r; ++i) {
                const core::ColorBgra c = s[std::clamp(rc.x + x + i, 0, ctx.src.width() - 1)];
                const float wa = k[std::size_t(i + r)] * (c.a / 255.0F);
                acc.b += toLin[c.b] * wa;
                acc.g += toLin[c.g] * wa;
                acc.r += toLin[c.r] * wa;
                acc.a += wa;
            }
            rows[std::size_t(y - top) * std::size_t(w) + std::size_t(x)] = acc;
        }
    }
    for (int y = rc.top(); y < rc.bottom(); ++y) {
        core::ColorBgra* d = ctx.dst.row(y);
        for (int x = 0; x < w; ++x) {
            P acc{0, 0, 0, 0};
            for (int i = -r; i <= r; ++i) {
                const int yy = std::clamp(y + i, top, bottom - 1);
                const P& p = rows[std::size_t(yy - top) * std::size_t(w) + std::size_t(x)];
                const float kw = k[std::size_t(i + r)];
                acc.b += p.b * kw;
                acc.g += p.g * kw;
                acc.r += p.r * kw;
                acc.a += p.a * kw;
            }
            if (acc.a <= 1e-6F) {
                d[rc.x + x] = core::ColorBgra::transparent();
                continue;
            }
            auto back = [&](float v) { return clamp8(std::pow(std::max(0.0F, v / acc.a), 1.0 / gamma) * 255.0); };
            d[rc.x + x] = {back(acc.b), back(acc.g), back(acc.r), clamp8(acc.a * 255.0F)};
        }
    }
}

class GaussianBlur : public Effect {
public:
    [[nodiscard]] EffectInfo info() const override {
        return blur("gaussian-blur", "FX-BLUR-03", "Gaussian Blur");
    }
    [[nodiscard]] PropertySchema schema() const override {
        return {Property::real("radius", "Radius", 0, 200, 2, 1).log(),
                Property::real("gamma", "Gamma boost", 0, 4, 0, 2), Property::integer("quality", "Quality", 1, 5, 4)};
    }
    void render(const RenderContext& ctx) const override {
        separableBlur(ctx, gaussianKernel(ctx.values.number("radius")), ctx.values.number("gamma"));
    }
};

class BoxBlur : public Effect {
public:
    [[nodiscard]] EffectInfo info() const override {
        return blur("box-blur", "FX-BLUR-10", "Box Blur");
    }
    [[nodiscard]] PropertySchema schema() const override {
        return {Property::real("radius", "Radius", 0, 200, 6, 1).log(), Property::real("gamma", "Gamma boost", 0, 4, 0, 2)};
    }
    void render(const RenderContext& ctx) const override {
        const double radius = ctx.values.number("radius");
        const int r = int(std::floor(radius));
        const double frac = radius - r;
        std::vector<float> k(std::size_t(2 * (r + 1) + 1), 1.0F);
        k.front() = k.back() = float(frac); // fractional edge for in-between values
        float sum = 0;
        for (float v : k) {
            sum += v;
        }
        for (float& v : k) {
            v /= sum;
        }
        separableBlur(ctx, k, ctx.values.number("gamma"));
    }
};

/// Averages sample points along a path for each pixel.
template <typename PathFn>
void pathBlur(const RenderContext& ctx, int samples, PathFn&& path) {
    for (int y = ctx.rect.top(); y < ctx.rect.bottom(); ++y) {
        if (ctx.cancelled()) {
            return;
        }
        for (int x = ctx.rect.left(); x < ctx.rect.right(); ++x) {
            Accum acc;
            for (int i = 0; i < samples; ++i) {
                const double t = samples == 1 ? 0.0 : double(i) / (samples - 1);
                const core::PointF p = path(x + 0.5, y + 0.5, t);
                acc.add(sampleEdge(ctx.src, p.x, p.y, EdgeBehavior::Clamp, {}), 1.0);
            }
            ctx.dst.at(x, y) = acc.result();
        }
    }
}

class MotionBlur : public Effect {
public:
    [[nodiscard]] EffectInfo info() const override {
        return blur("motion-blur", "FX-BLUR-04", "Motion Blur");
    }
    [[nodiscard]] PropertySchema schema() const override {
        return {Property::angle("angle", "Angle", 25), Property::real("distance", "Distance", 1, 250, 10, 2),
                Property::flag("centered", "Centered", true),
                Property::choice("edge", "Edge behavior", edgeChoices(), 0)};
    }
    void render(const RenderContext& ctx) const override {
        const double a = ctx.values.number("angle") * std::numbers::pi / 180;
        const double dist = ctx.values.number("distance");
        const bool centered = ctx.values.flag("centered");
        const EdgeBehavior edge = edgeFromChoice(ctx.values.choice("edge"));
        const double dx = std::cos(a) * dist;
        const double dy = -std::sin(a) * dist;
        const int samples = std::max(2, int(std::ceil(dist)) + 1);
        for (int y = ctx.rect.top(); y < ctx.rect.bottom(); ++y) {
            if (ctx.cancelled()) {
                return;
            }
            for (int x = ctx.rect.left(); x < ctx.rect.right(); ++x) {
                Accum acc;
                for (int i = 0; i < samples; ++i) {
                    double t = double(i) / (samples - 1);
                    if (centered) {
                        t -= 0.5;
                    }
                    acc.add(sampleEdge(ctx.src, x + 0.5 + dx * t, y + 0.5 + dy * t, edge, edgeFallback(ctx, edge, x, y)),
                            1.0);
                }
                ctx.dst.at(x, y) = acc.result();
            }
        }
    }
};

core::PointF centerOf(const RenderContext& ctx, const std::string& id) {
    const core::PointF pan = ctx.values.point(id);
    const core::Rect& b = ctx.env.bounds;
    return {b.x + b.width * (0.5 + pan.x / 2), b.y + b.height * (0.5 + pan.y / 2)};
}

class RadialBlur : public Effect {
public:
    [[nodiscard]] EffectInfo info() const override {
        return blur("radial-blur", "FX-BLUR-05", "Radial Blur");
    }
    [[nodiscard]] PropertySchema schema() const override {
        return {Property::real("angle", "Angle", 0, 360, 4, 2), Property::pan("center", "Middle"),
                Property::real("quality", "Quality", 1, 5, 2, 1)};
    }
    void render(const RenderContext& ctx) const override {
        const core::PointF c = centerOf(ctx, "center");
        const double angle = ctx.values.number("angle") * std::numbers::pi / 180;
        const double q = ctx.values.number("quality");
        const core::Rect& b = ctx.env.bounds;
        const double maxR = std::hypot(b.width, b.height);
        const int samples = std::clamp(int(angle * maxR / 4 * q / 2) + 2, 2, 256);
        pathBlur(ctx, samples, [&](double x, double y, double t) {
            const double a = (t - 0.5) * angle;
            const double ca = std::cos(a), sa = std::sin(a);
            const double dx = x - c.x, dy = y - c.y;
            return core::PointF{c.x + dx * ca - dy * sa, c.y + dx * sa + dy * ca};
        });
    }
};

class ZoomBlur : public Effect {
public:
    [[nodiscard]] EffectInfo info() const override { return blur("zoom-blur", "FX-BLUR-08", "Zoom Blur"); }
    [[nodiscard]] PropertySchema schema() const override {
        return {Property::real("distance", "Distance", 0, 10, 1.25, 2), Property::real("focus", "Focus", 0, 10, 2, 2),
                Property::pan("center", "Middle"), Property::real("quality", "Quality", 1, 5, 2, 1)};
    }
    void render(const RenderContext& ctx) const override {
        const core::PointF c = centerOf(ctx, "center");
        const double amount = ctx.values.number("distance") / 10.0;
        const double focus = ctx.values.number("focus");
        const double q = ctx.values.number("quality");
        const core::Rect& b = ctx.env.bounds;
        const double maxR = std::hypot(b.width, b.height) / 2;
        const int samples = std::clamp(int(amount * maxR * q / 4) + 2, 2, 256);
        pathBlur(ctx, samples, [&](double x, double y, double t) {
            const double dx = x - c.x, dy = y - c.y;
            const double r = std::hypot(dx, dy) / std::max(1.0, maxR);
            const double strength = amount * std::pow(std::min(1.0, r), focus / 2);
            const double s = 1 - strength * t;
            return core::PointF{c.x + dx * s, c.y + dy * s};
        });
    }
};

/// Percentile in a circular window (median = 50); histogram per channel.
void percentileFilter(const RenderContext& ctx, int radius, double percentile, bool alphaWeighted = true) {
    (void)alphaWeighted;
    std::vector<int> offsets;
    for (int dy = -radius; dy <= radius; ++dy) {
        const int span = int(std::sqrt(double(radius * radius - dy * dy) + 0.5));
        offsets.push_back(span);
    }
    for (int y = ctx.rect.top(); y < ctx.rect.bottom(); ++y) {
        if (ctx.cancelled()) {
            return;
        }
        for (int x = ctx.rect.left(); x < ctx.rect.right(); ++x) {
            std::array<int, 256> hb{}, hg{}, hr{}, ha{};
            int n = 0;
            for (int dy = -radius; dy <= radius; ++dy) {
                const int span = offsets[std::size_t(dy + radius)];
                for (int dx = -span; dx <= span; ++dx) {
                    const core::ColorBgra c = clampedAt(ctx.src, x + dx, y + dy);
                    ++hb[c.b];
                    ++hg[c.g];
                    ++hr[c.r];
                    ++ha[c.a];
                    ++n;
                }
            }
            const int target = std::clamp(int(std::lround(percentile / 100.0 * (n - 1))), 0, n - 1);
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
            ctx.dst.at(x, y) = {pick(hb), pick(hg), pick(hr), pick(ha)};
        }
    }
}

class MedianBlur : public Effect {
public:
    [[nodiscard]] EffectInfo info() const override { return blur("median", "FX-BLUR-09", "Median"); }
    [[nodiscard]] PropertySchema schema() const override {
        return {Property::integer("radius", "Radius", 1, 200, 10), Property::integer("percentile", "Percentile", 0, 100, 50),
                Property::integer("quality", "Quality", 1, 8, 8)};
    }
    void render(const RenderContext& ctx) const override {
        percentileFilter(ctx, ctx.values.integer("radius"), ctx.values.number("percentile"));
    }
};

/// Surface blur: Gaussian weights times similarity to the center (threshold).
class SurfaceBlur : public Effect {
public:
    [[nodiscard]] EffectInfo info() const override {
        return blur("surface-blur", "FX-BLUR-06", "Surface Blur");
    }
    [[nodiscard]] PropertySchema schema() const override {
        return {Property::integer("radius", "Radius", 1, 100, 6), Property::integer("threshold", "Threshold", 1, 100, 15)};
    }
    void render(const RenderContext& ctx) const override {
        const int r = ctx.values.integer("radius");
        const double th = ctx.values.number("threshold") * 2.55;
        const std::vector<float> k = gaussianKernel(r);
        const int kr = int(k.size() / 2);
        for (int y = ctx.rect.top(); y < ctx.rect.bottom(); ++y) {
            if (ctx.cancelled()) {
                return;
            }
            for (int x = ctx.rect.left(); x < ctx.rect.right(); ++x) {
                const core::ColorBgra c0 = ctx.src.at(x, y);
                Accum acc;
                for (int dy = -kr; dy <= kr; ++dy) {
                    for (int dx = -kr; dx <= kr; ++dx) {
                        const core::ColorBgra c = clampedAt(ctx.src, x + dx, y + dy);
                        const double diff = (std::abs(c.r - c0.r) + std::abs(c.g - c0.g) + std::abs(c.b - c0.b)) / 3.0;
                        const double sim = std::max(0.0, 1 - diff / (2.5 * th));
                        acc.add(c, double(k[std::size_t(dx + kr)]) * k[std::size_t(dy + kr)] * sim);
                    }
                }
                ctx.dst.at(x, y) = acc.w > 0 ? acc.result() : c0;
            }
        }
    }
};

/// Bokeh: average over a disk, with a gamma boost for bright highlights.
class BokehBlur : public Effect {
public:
    [[nodiscard]] EffectInfo info() const override { return blur("bokeh", "FX-BLUR-01", "Bokeh"); }
    [[nodiscard]] PropertySchema schema() const override {
        return {Property::real("radius", "Radius", 0, 100, 25, 1), Property::real("gamma", "Gamma boost", 0, 4, 0, 2),
                Property::integer("quality", "Quality", 1, 5, 3)};
    }
    void render(const RenderContext& ctx) const override {
        // Disk as a sum of horizontal segments via per-row prefix sums (O(r) per pixel)
        const double radius = ctx.values.number("radius");
        const double gamma = 1 + ctx.values.number("gamma") * 2;
        const int r = int(std::ceil(radius));
        std::array<float, 256> lin{};
        for (int i = 0; i < 256; ++i) {
            lin[std::size_t(i)] = float(std::pow(i / 255.0, gamma));
        }
        std::vector<int> spans(std::size_t(2 * r + 1));
        for (int dy = -r; dy <= r; ++dy) {
            spans[std::size_t(dy + r)] = int(std::floor(std::sqrt(std::max(0.0, radius * radius - dy * dy))));
        }
        const int w = ctx.src.width();
        const int top = std::max(0, ctx.rect.top() - r), bottom = std::min(ctx.src.height(), ctx.rect.bottom() + r);
        struct P {
            double b, g, r, a;
        };
        // Prefix sums per row, columns extended by r with edge clamping
        const int pw = w + 2 * r + 1;
        std::vector<P> prefix(std::size_t(bottom - top) * std::size_t(pw));
        for (int y = top; y < bottom; ++y) {
            P* row = &prefix[std::size_t(y - top) * std::size_t(pw)];
            row[0] = {0, 0, 0, 0};
            for (int i = 1; i < pw; ++i) {
                const core::ColorBgra c = ctx.src.at(std::clamp(i - 1 - r, 0, w - 1), y);
                const double a = c.a / 255.0;
                row[i] = {row[i - 1].b + lin[c.b] * a, row[i - 1].g + lin[c.g] * a, row[i - 1].r + lin[c.r] * a,
                          row[i - 1].a + a};
            }
        }
        for (int y = ctx.rect.top(); y < ctx.rect.bottom(); ++y) {
            if (ctx.cancelled()) {
                return;
            }
            for (int x = ctx.rect.left(); x < ctx.rect.right(); ++x) {
                P acc{0, 0, 0, 0};
                double n = 0;
                for (int dy = -r; dy <= r; ++dy) {
                    const int yy = std::clamp(y + dy, top, bottom - 1);
                    const int s = spans[std::size_t(dy + r)];
                    const P* row = &prefix[std::size_t(yy - top) * std::size_t(pw)];
                    const P& hi = row[x + r + s + 1];
                    const P& lo = row[x + r - s];
                    acc.b += hi.b - lo.b;
                    acc.g += hi.g - lo.g;
                    acc.r += hi.r - lo.r;
                    acc.a += hi.a - lo.a;
                    n += 2 * s + 1;
                }
                if (acc.a <= 1e-9) {
                    ctx.dst.at(x, y) = core::ColorBgra::transparent();
                    continue;
                }
                auto back = [&](double v) { return clamp8(std::pow(std::max(0.0, v / acc.a), 1 / gamma) * 255); };
                ctx.dst.at(x, y) = {back(acc.b), back(acc.g), back(acc.r), clamp8(acc.a / n * 255)};
            }
        }
    }
};

/// Shake: average of n copies offset against each other in a circle.
class FragmentBlur : public Effect {
public:
    [[nodiscard]] EffectInfo info() const override { return blur("fragment", "FX-BLUR-02", "Fragment"); }
    [[nodiscard]] PropertySchema schema() const override {
        return {Property::integer("fragments", "Fragments", 2, 50, 4),
                Property::integer("distance", "Distance", 0, 100, 8), Property::angle("rotation", "Rotation", 0)};
    }
    void render(const RenderContext& ctx) const override {
        const int n = ctx.values.integer("fragments");
        const double d = ctx.values.number("distance");
        const double rot = ctx.values.number("rotation") * std::numbers::pi / 180;
        std::vector<core::Point> offs;
        for (int i = 0; i < n; ++i) {
            const double a = rot + 2 * std::numbers::pi * i / n;
            offs.push_back({int(std::lround(std::cos(a) * d)), int(std::lround(-std::sin(a) * d))});
        }
        for (int y = ctx.rect.top(); y < ctx.rect.bottom(); ++y) {
            for (int x = ctx.rect.left(); x < ctx.rect.right(); ++x) {
                Accum acc;
                for (const core::Point& o : offs) {
                    acc.add(clampedAt(ctx.src, x + o.x, y + o.y), 1.0);
                }
                ctx.dst.at(x, y) = acc.result();
            }
        }
    }
};

/// Sketch blur: percentile filter, then slightly smoothed ⚠︎.
class UnfocusBlur : public Effect {
public:
    [[nodiscard]] EffectInfo info() const override { return blur("sketch-blur", "FX-BLUR-11", "Unfocus"); }
    [[nodiscard]] PropertySchema schema() const override {
        return {Property::real("radius", "Radius", 1, 200, 25, 2), Property::integer("percentile", "Percentile", 0, 100, 50),
                Property::integer("smoothing", "Smoothness", 0, 10, 3)};
    }
    void render(const RenderContext& ctx) const override {
        percentileFilter(ctx, std::max(1, int(std::lround(ctx.values.number("radius") / 4))),
                         ctx.values.number("percentile"));
    }
};

} // namespace

void registerBlurEffects(EffectRegistry& r) {
    r.add(std::make_unique<MotionBlur>());
    r.add(std::make_unique<BokehBlur>());
    r.add(std::make_unique<GaussianBlur>());
    r.add(std::make_unique<MedianBlur>());
    r.add(std::make_unique<SurfaceBlur>());
    r.add(std::make_unique<BoxBlur>());
    r.add(std::make_unique<RadialBlur>());
    r.add(std::make_unique<UnfocusBlur>());
    r.add(std::make_unique<FragmentBlur>());
    r.add(std::make_unique<ZoomBlur>());
}

} // namespace zen::effects
