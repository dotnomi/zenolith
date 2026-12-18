// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// Color reduction for palette formats (PNG/BMP/TIFF with 8 bits or fewer, GIF).
// As in the save dialogs of the original: median cut or octree method,
// dithering level 0–8 and transparency threshold.

#include <zen/core/ColorBgra.h>

#include <cstdint>
#include <vector>

namespace zen::core {

enum class QuantizeMethod : std::uint8_t { MedianCut, Octree };

struct QuantizeOptions {
    int maxColors = 256;          ///< including the transparent entry
    QuantizeMethod method = QuantizeMethod::Octree;
    int ditherLevel = 7;          ///< 0 = off, 8 = full error diffusion (Floyd–Steinberg)
    int alphaThreshold = 128;     ///< alpha below this becomes fully transparent
    bool allowTransparency = true; ///< false: alpha is ignored (BMP/TIFF without alpha)
};

struct IndexedImage {
    int width = 0;
    int height = 0;
    std::vector<ColorBgra> palette;
    std::vector<std::uint8_t> indices; ///< width × height
    int transparentIndex = -1;         ///< −1: no transparency
};

/// Reduces a BGRA image to at most maxColors colors. If the image contains no more colors
/// than allowed, it is taken over losslessly (without dithering).
[[nodiscard]] IndexedImage quantize(const ColorBgra* pixels, int width, int height, const QuantizeOptions& options);

/// Bit depth that "Auto-detect" picks ⚠︎: 8 for at most 256 colors and only fully
/// opaque or fully transparent pixels, otherwise 32 with or 24 without transparency.
[[nodiscard]] int autoBitDepth(const ColorBgra* pixels, std::size_t count, bool allowIndexed = true);

} // namespace zen::core
