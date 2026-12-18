// SPDX-License-Identifier: GPL-3.0-or-later
#include <zen/effects/EffectKit.h>

#include <zen/core/Compositor.h>
#include <zen/core/Layer.h>

#include <atomic>
#include <thread>

namespace zen::effects {

std::vector<std::string> edgeChoices() {
    return {"Clamp", "Reflect", "Wrap", "Primary Color", "Secondary Color", "Transparent", "Original"};
}

EdgeBehavior edgeFromChoice(int choice) {
    static const EdgeBehavior kMap[] = {EdgeBehavior::Clamp,     EdgeBehavior::Reflect,     EdgeBehavior::Wrap,
                                        EdgeBehavior::Primary,   EdgeBehavior::Secondary,   EdgeBehavior::Transparent,
                                        EdgeBehavior::Original};
    return kMap[std::clamp(choice, 0, 6)];
}

core::ColorBgra edgeFallback(const RenderContext& ctx, EdgeBehavior edge, int x, int y) {
    switch (edge) {
    case EdgeBehavior::Primary: return ctx.env.primary;
    case EdgeBehavior::Secondary: return ctx.env.secondary;
    case EdgeBehavior::Original: return ctx.src.at(x, y);
    default: return core::ColorBgra::transparent();
    }
}

std::vector<std::string> blendChoices() {
    std::vector<std::string> out = {"Overwrite", "Over (Normal)"};
    for (int i = 1; i < core::kBlendModeCount; ++i) {
        out.emplace_back(core::blendModeName(core::BlendMode(i)));
    }
    return out;
}

void blendInto(const RenderContext& ctx, int choice, int x, int y, core::ColorBgra color) {
    if (choice <= 0) {
        ctx.dst.at(x, y) = color;
        return;
    }
    core::ColorBgra out = ctx.src.at(x, y);
    core::blendLayer(core::BlendMode(std::min(choice - 1, core::kBlendModeCount - 1)), &out, &color, 1, 255);
    ctx.dst.at(x, y) = out;
}

namespace {
std::uint32_t hash3(int x, int y, std::uint32_t seed) {
    std::uint32_t h = std::uint32_t(x) * 374761393U + std::uint32_t(y) * 668265263U + seed * 2246822519U;
    h = (h ^ (h >> 13)) * 1274126177U;
    return h ^ (h >> 16);
}
double grad(int ix, int iy, std::uint32_t seed, double dx, double dy) {
    const double a = (hash3(ix, iy, seed) & 0xFFFF) / 65536.0 * 2 * 3.14159265358979323846;
    return std::cos(a) * dx + std::sin(a) * dy;
}
double fade(double t) { return t * t * t * (t * (t * 6 - 15) + 10); }
} // namespace

double perlin(double x, double y, std::uint32_t seed) {
    const int x0 = int(std::floor(x));
    const int y0 = int(std::floor(y));
    const double fx = x - x0, fy = y - y0;
    const double n00 = grad(x0, y0, seed, fx, fy);
    const double n10 = grad(x0 + 1, y0, seed, fx - 1, fy);
    const double n01 = grad(x0, y0 + 1, seed, fx, fy - 1);
    const double n11 = grad(x0 + 1, y0 + 1, seed, fx - 1, fy - 1);
    const double u = fade(fx), v = fade(fy);
    const double nx0 = n00 + u * (n10 - n00);
    const double nx1 = n01 + u * (n11 - n01);
    return std::clamp((nx0 + v * (nx1 - nx0)) * 1.4142, -1.0, 1.0);
}

double fbm(double x, double y, int octaves, double persistence, std::uint32_t seed, bool turbulence) {
    double sum = 0, amp = 1, norm = 0, freq = 1;
    for (int o = 0; o < octaves; ++o) {
        const double n = perlin(x * freq, y * freq, seed + std::uint32_t(o) * 131U);
        sum += (turbulence ? std::abs(n) : n) * amp;
        norm += amp;
        amp *= persistence;
        freq *= 2;
    }
    return norm > 0 ? sum / norm : 0;
}

void parallelRows(int begin, int end, const std::function<void(int)>& fn) {
    std::atomic<int> next{begin};
    auto worker = [&] {
        for (int y = next.fetch_add(1); y < end; y = next.fetch_add(1)) {
            fn(y);
        }
    };
    const int count = std::clamp(int(std::thread::hardware_concurrency()), 1, std::max(1, end - begin));
    std::vector<std::thread> pool;
    for (int i = 1; i < count; ++i) {
        pool.emplace_back(worker);
    }
    worker();
    for (auto& t : pool) {
        t.join();
    }
}

core::ImageBuffer blurredCopy(const core::ImageBuffer& src, double radius, const core::Rect& area) {
    core::ImageBuffer out = src;
    const std::vector<float> k = gaussianKernel(radius);
    const int r = int(k.size() / 2);
    if (r == 0) {
        return out;
    }
    const core::Rect img = core::Rect::fromSize(src.size);
    const core::Rect ext = core::Rect{area.x - r, area.y - r, area.width + 2 * r, area.height + 2 * r}.intersected(img);
    struct P {
        float b, g, r, a;
    };
    std::vector<P> tmp(std::size_t(ext.width) * std::size_t(ext.height));
    parallelRows(ext.top(), ext.bottom(), [&](int y) {
        for (int x = ext.left(); x < ext.right(); ++x) {
            P acc{0, 0, 0, 0};
            for (int i = -r; i <= r; ++i) {
                const core::ColorBgra c = src.at(std::clamp(x + i, 0, src.width() - 1), y);
                const float w = k[std::size_t(i + r)] * c.a;
                acc.b += c.b * w;
                acc.g += c.g * w;
                acc.r += c.r * w;
                acc.a += w;
            }
            tmp[std::size_t(y - ext.y) * std::size_t(ext.width) + std::size_t(x - ext.x)] = acc;
        }
    });
    const core::Rect target = area.intersected(img);
    parallelRows(target.top(), target.bottom(), [&](int y) {
        for (int x = target.left(); x < target.right(); ++x) {
            P acc{0, 0, 0, 0};
            for (int i = -r; i <= r; ++i) {
                const int yy = std::clamp(y + i, ext.top(), ext.bottom() - 1);
                const P& p = tmp[std::size_t(yy - ext.y) * std::size_t(ext.width) + std::size_t(x - ext.x)];
                const float w = k[std::size_t(i + r)];
                acc.b += p.b * w;
                acc.g += p.g * w;
                acc.r += p.r * w;
                acc.a += p.a * w;
            }
            out.at(x, y) = acc.a <= 0.0F ? core::ColorBgra::transparent()
                                         : core::ColorBgra{clamp8(acc.b / acc.a), clamp8(acc.g / acc.a),
                                                           clamp8(acc.r / acc.a), clamp8(acc.a)};
        }
    });
    return out;
}

core::PointF panCenter(const RenderContext& ctx, const std::string& id) {
    const core::PointF pan = ctx.values.point(id);
    const core::Rect& b = ctx.env.bounds;
    return {b.x + b.width * (0.5 + pan.x / 2), b.y + b.height * (0.5 + pan.y / 2)};
}

void renderMapped(const RenderContext& ctx, int quality, EdgeBehavior edge,
                  const std::function<bool(double&, double&)>& map) {
    const int q = std::clamp(quality, 1, 5);
    for (int y = ctx.rect.top(); y < ctx.rect.bottom(); ++y) {
        if (ctx.cancelled()) {
            return;
        }
        for (int x = ctx.rect.left(); x < ctx.rect.right(); ++x) {
            const core::ColorBgra fallback = edgeFallback(ctx, edge, x, y);
            Accum acc;
            for (int sy = 0; sy < q; ++sy) {
                for (int sx = 0; sx < q; ++sx) {
                    double u = x + (sx + 0.5) / q;
                    double v = y + (sy + 0.5) / q;
                    if (!map(u, v)) {
                        acc.add(fallback, 1);
                        continue;
                    }
                    acc.add(sampleEdge(ctx.src, u, v, edge, fallback), 1);
                }
            }
            ctx.dst.at(x, y) = acc.result();
        }
    }
}

void copyPrepared(const RenderContext& ctx) {
    const auto& img = static_cast<const PreparedImage*>(ctx.prepared)->image;
    for (int y = ctx.rect.top(); y < ctx.rect.bottom(); ++y) {
        for (int x = ctx.rect.left(); x < ctx.rect.right(); ++x) {
            ctx.dst.at(x, y) = img.at(x, y);
        }
    }
}

} // namespace zen::effects
