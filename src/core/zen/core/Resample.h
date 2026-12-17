// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// Resize image (IMG-03, DLG-RESIZE): resampling modes as in the original 5.2.

#include <zen/core/Transform.h>

#include <cstdint>

namespace zen::core {

/// Order and names as in the original's drop-down list.
enum class ResamplingMode : std::uint8_t {
    Bicubic,            ///< Catmull-Rom
    BicubicSmooth,      ///< cubic B-spline (softer) ⚠︎
    Bilinear,           ///< triangle filter, area-preserving when downscaling
    BilinearLowQuality, ///< simple bilinear sampling without area averaging
    AdaptiveSharp,      ///< Lanczos-2 when upscaling, Lanczos-3 when downscaling ⚠︎
    Lanczos,            ///< Lanczos-3
    Fant,               ///< area average (box filter)
    NearestNeighbor,
};
inline constexpr int kResamplingModeCount = 8;

[[nodiscard]] const char* resamplingModeName(ResamplingMode mode);

/// Scales the buffer to `size`. Computed premultiplied; with `gammaCorrect`
/// additionally in linear light (sRGB → linear → sRGB).
[[nodiscard]] ImageBuffer resample(const ImageBuffer& src, Size size, ResamplingMode mode, bool gammaCorrect);

} // namespace zen::core
