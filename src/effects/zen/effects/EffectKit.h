// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// Building blocks shared by several effects: edge behavior, blend mode, noise, blurring,
// supersampled sampling for distorting effects.

#include <zen/effects/Effect.h>
#include <zen/effects/PixelMath.h>

#include <functional>
#include <string>
#include <vector>

namespace zen::effects {

/// "Edge behavior" choice list and mapping.
[[nodiscard]] std::vector<std::string> edgeChoices();
[[nodiscard]] EdgeBehavior edgeFromChoice(int choice);
/// Fallback color for primary/secondary color or original.
[[nodiscard]] core::ColorBgra edgeFallback(const RenderContext& ctx, EdgeBehavior edge, int x, int y);

/// "Blend mode" choice list of the render effects: "Overwrite", then the layer blend modes.
[[nodiscard]] std::vector<std::string> blendChoices();
/// Writes `color` over the original into dst(x, y) according to the blend mode.
void blendInto(const RenderContext& ctx, int choice, int x, int y, core::ColorBgra color);

/// Gradient noise (−1 … 1) and fractal sum (octaves, roughness = persistence).
[[nodiscard]] double perlin(double x, double y, std::uint32_t seed);
[[nodiscard]] double fbm(double x, double y, int octaves, double persistence, std::uint32_t seed, bool turbulence = false);

/// Distributes rows [begin, end) across all cores.
void parallelRows(int begin, int end, const std::function<void(int y)>& fn);

/// Gaussian-blurred copy; `area` is computed (plus nothing outside the image).
[[nodiscard]] core::ImageBuffer blurredCopy(const core::ImageBuffer& src, double radius, const core::Rect& area);

/// Center point from a pan value (−1 … 1) relative to the effect area.
[[nodiscard]] core::PointF panCenter(const RenderContext& ctx, const std::string& id);

/// Distortion: `map` maps target coordinates to source coordinates (false = edge color).
/// `quality` 1 … 5 → q×q sample points per pixel.
void renderMapped(const RenderContext& ctx, int quality, EdgeBehavior edge,
                  const std::function<bool(double& x, double& y)>& map);

/// Small helper for effects with their own schema.
class SimpleEffect : public Effect {
public:
    using RenderFn = std::function<void(const RenderContext&)>;
    using PrepareFn = std::function<std::shared_ptr<const void>(const core::ImageBuffer&, const PropertyValues&,
                                                                const EffectEnvironment&)>;
    SimpleEffect(EffectInfo info, PropertySchema schema, RenderFn render, PrepareFn prepare = {})
        : m_info(std::move(info)), m_schema(std::move(schema)), m_render(std::move(render)),
          m_prepare(std::move(prepare)) {}
    [[nodiscard]] EffectInfo info() const override { return m_info; }
    [[nodiscard]] PropertySchema schema() const override { return m_schema; }
    [[nodiscard]] std::shared_ptr<const void> prepare(const core::ImageBuffer& src, const PropertyValues& v,
                                                      const EffectEnvironment& env) const override {
        return m_prepare ? m_prepare(src, v, env) : nullptr;
    }
    void render(const RenderContext& ctx) const override { m_render(ctx); }

private:
    EffectInfo m_info;
    PropertySchema m_schema;
    RenderFn m_render;
    PrepareFn m_prepare;
};

/// Effect whose entire result is produced in prepare() (e.g. error diffusion); render copies.
struct PreparedImage {
    core::ImageBuffer image;
};
void copyPrepared(const RenderContext& ctx);

[[nodiscard]] inline EffectInfo effectInfo(std::string id, std::string inv, std::string name, std::string category) {
    return EffectInfo{std::move(id), std::move(inv), std::move(name), std::move(category), true, {}, {}};
}

} // namespace zen::effects
