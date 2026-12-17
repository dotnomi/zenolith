// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <bit>
#include <cstdint>

namespace zen::core {

/// One pixel: BGRA8, sRGB, not premultiplied.
/// The memory order B, G, R, A matches QImage::Format_ARGB32 on little-endian.
struct ColorBgra {
    std::uint8_t b = 0;
    std::uint8_t g = 0;
    std::uint8_t r = 0;
    std::uint8_t a = 0;

    static constexpr ColorBgra fromRgba(std::uint8_t red, std::uint8_t green, std::uint8_t blue,
                                        std::uint8_t alpha = 255) {
        return {blue, green, red, alpha};
    }

    static constexpr ColorBgra transparent() { return {0, 0, 0, 0}; }
    static constexpr ColorBgra white() { return {255, 255, 255, 255}; }
    static constexpr ColorBgra black() { return {0, 0, 0, 255}; }

    friend constexpr bool operator==(const ColorBgra&, const ColorBgra&) = default;
};

static_assert(sizeof(ColorBgra) == 4, "ColorBgra must be exactly 4 bytes");
static_assert(std::endian::native == std::endian::little,
              "Zenolith requires little-endian (memory layout BGRA = ARGB32)");

} // namespace zen::core
