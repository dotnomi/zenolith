// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <zen/core/Document.h>

#include <cstddef>
#include <cstdint>
#include <vector>

namespace zen::core {

/// Blends `count` pixels from `src` with opacity `opacity` in "Normal" mode over `dst`.
/// Both buffers are BGRA8, not premultiplied. Exact (integer) rounding.
void blendNormal(ColorBgra* dst, const ColorBgra* src, int count, std::uint8_t opacity);

/// Like blendNormal, but with a layer blend mode: the color comes from the blend function
/// B(bottom, top), the opacity as in "Normal" (Porter-Duff "over", W3C compositing).
/// ⚠︎ Check the formulas against golden images of the original (LAY-BLEND-xx).
void blendLayer(BlendMode mode, ColorBgra* dst, const ColorBgra* src, int count, std::uint8_t opacity);

/// Blend function of one channel (0 … 255): b = bottom, s = top.
[[nodiscard]] int blendChannel(BlendMode mode, int b, int s);

/// Composites all visible layers in the area `rect` into `dst` (stride in pixels).
/// The background is transparent.
void compositeRect(const Document& document, const Rect& rect, ColorBgra* dst, std::ptrdiff_t dstStride);

/// The whole image as a contiguous buffer (row by row, width = stride).
[[nodiscard]] std::vector<ColorBgra> flatten(const Document& document);

} // namespace zen::core
