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

/// Composites all visible layers in the area `rect` into `dst` (stride in pixels).
/// The background is transparent.
void compositeRect(const Document& document, const Rect& rect, ColorBgra* dst, std::ptrdiff_t dstStride);

/// The whole image as a contiguous buffer (row by row, width = stride).
[[nodiscard]] std::vector<ColorBgra> flatten(const Document& document);

} // namespace zen::core
