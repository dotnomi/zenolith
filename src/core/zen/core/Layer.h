// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <zen/core/TiledSurface.h>

#include <cstdint>
#include <string>

namespace zen::core {

/// Layer blend modes. More modes follow in phase 3 (LAY-BLEND).
enum class BlendMode : std::uint8_t {
    Normal,
};

[[nodiscard]] const char* blendModeName(BlendMode mode);

struct Layer {
    std::string name;
    bool visible = true;
    BlendMode blendMode = BlendMode::Normal;
    std::uint8_t opacity = 255;
    TiledSurface surface;
};

} // namespace zen::core
