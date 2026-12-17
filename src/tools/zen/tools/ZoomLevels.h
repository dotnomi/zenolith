// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <span>

namespace zen::tools {

/// Fixed zoom levels for zoom in/out (factor, 1.0 = 100 %).
/// Verify list and limits against the original (P0-INV) ⚠︎
[[nodiscard]] std::span<const double> zoomPresets();

inline constexpr double kMinZoom = 0.01;
inline constexpr double kMaxZoom = 32.0;

/// Next larger or smaller level; returns the limit if there is none left.
[[nodiscard]] double nextZoomIn(double scale);
[[nodiscard]] double nextZoomOut(double scale);

} // namespace zen::tools
