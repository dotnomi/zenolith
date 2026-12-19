// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <zen/core/ColorBgra.h>

#include <cstdint>

namespace zen::core {

/// OPT-04 fill style: 0 = solid color, 1 … kHatchCount = hatch patterns in the order of the
/// original 5.2 (Horizontal, Vertical, … Solid Diamond).
inline constexpr int kHatchCount = 53;

/// Coverage of the foreground color (0–255) in the pattern at image pixel (x, y); the pattern repeats every 8 px.
[[nodiscard]] std::uint8_t hatchCoverage(int hatch, int x, int y);
/// Display name as in the original (translatable).
[[nodiscard]] const char* hatchName(int hatch);

/// Color a tool paints with: solid or a pattern of foreground and background color.
struct PaintFill {
    int hatch = 0;
    ColorBgra foreground;
    ColorBgra background;

    [[nodiscard]] ColorBgra at(int x, int y) const;
};

} // namespace zen::core
