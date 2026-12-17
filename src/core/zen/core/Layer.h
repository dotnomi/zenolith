// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <zen/core/TiledSurface.h>

#include <cstdint>
#include <string>

namespace zen::core {

/// Layer blend modes (LAY-BLEND) in the order of the original 5.2.
enum class BlendMode : std::uint8_t {
    Normal,
    Multiply,
    Additive,
    ColorBurn,
    ColorDodge,
    Reflect,
    Glow,
    Overlay,
    Difference,
    Negation,
    Lighten,
    Darken,
    Screen,
    Xor,
};
inline constexpr int kBlendModeCount = 14;

/// Display name as in the original (translatable).
[[nodiscard]] const char* blendModeName(BlendMode mode);

struct Layer {
    std::string name;
    bool visible = true;
    BlendMode blendMode = BlendMode::Normal;
    std::uint8_t opacity = 255;
    TiledSurface surface;
};

} // namespace zen::core
