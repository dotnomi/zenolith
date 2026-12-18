// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// Gradient (TOOL-10). Types, repetition and modes as observed in the original 5.2;
// the formulas for diamond, conical and spiral are reconstructed ⚠︎.

#include <zen/core/Document.h>
#include <zen/core/Raster.h>
#include <zen/core/TiledSurface.h>

#include <vector>

namespace zen::core {

enum class GradientType : std::uint8_t {
    Linear,
    LinearReflected, ///< "Linear (Reflected)"
    Diamond,         ///< "Diamond"
    Radial,
    Conical,         ///< "Conical"
    SpiralClockwise,
    SpiralCounterClockwise,
};
inline constexpr int kGradientTypeCount = 7;

enum class GradientRepeat : std::uint8_t {
    None,     ///< "No Repeat"
    Sawtooth, ///< "Sawtooth Repeat"
    Triangle, ///< "Triangle Repeat"
};

struct GradientParams {
    GradientType type = GradientType::Linear;
    GradientRepeat repeat = GradientRepeat::None;
    bool alphaOnly = false; ///< transparency gradient: changes only the layer's opacity
    bool antialias = true;
    PointF start;
    PointF end;
    ColorBgra startColor = ColorBgra::black();
    ColorBgra endColor = ColorBgra::white();
    PaintBlend blend = PaintBlend::Normal;
    BlendMode blendMode = BlendMode::Normal;
};

/// Gradient position 0 … 1 (before the repetition it may lie outside) at point (x, y).
[[nodiscard]] double gradientPosition(const GradientParams& params, double x, double y);
/// Applies the repetition; result 0 … 1.
[[nodiscard]] double applyGradientRepeat(GradientRepeat repeat, double t);
/// Color at position t (interpolated premultiplied).
[[nodiscard]] ColorBgra gradientColor(ColorBgra a, ColorBgra b, double t);

/// Draws the gradient onto the layer. It starts from the state `before` (tiles before the
/// gradient), so the gradient can be redrawn any number of times while it is adjusted.
/// Limited to the document's selection. Returns the changed area.
Rect renderGradient(Document& document, int layerIndex, const std::vector<TilePtr>& before,
                    const GradientParams& params);

} // namespace zen::core
