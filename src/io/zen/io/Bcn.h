// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// Block compression for DDS (BC1–BC5, BC7), fully self-implemented from the public
// DirectX specification. A block covers 4 × 4 pixels, row by row.

#include <zen/core/ColorBgra.h>

#include <array>
#include <cstdint>

namespace zen::io::bcn {

using Block = std::array<core::ColorBgra, 16>;
using Channel = std::array<std::uint8_t, 16>;

struct EncodeOptions {
    bool perceptual = true; ///< Error metric "Perceptual" (otherwise "Uniform")
    bool dither = false;    ///< Error diffusion within the block (BC1–BC3)
    int effort = 1;         ///< 0 fast, 1 medium, 2 thorough (BC7)
};

// Decoding
void decodeBc1(const std::uint8_t* src, Block& out, bool allowTransparent = true);
void decodeBc2(const std::uint8_t* src, Block& out);
void decodeBc3(const std::uint8_t* src, Block& out);
/// BC4: one channel. Signed values −1 … 1 are mapped to 0 … 255.
void decodeBc4(const std::uint8_t* src, Channel& out, bool isSigned = false);
/// BC7: all eight modes; invalid blocks become transparent black.
void decodeBc7(const std::uint8_t* src, Block& out);

// Encoding
/// allowTransparent: pixels with alpha < 128 become transparent via the three-color mode.
void encodeBc1(const Block& in, std::uint8_t* dst, const EncodeOptions& options, bool allowTransparent);
void encodeBc2(const Block& in, std::uint8_t* dst, const EncodeOptions& options);
void encodeBc3(const Block& in, std::uint8_t* dst, const EncodeOptions& options);
/// Signed: 0 … 255 corresponds to −1 … 1.
void encodeBc4(const Channel& in, std::uint8_t* dst, bool isSigned = false);
/// BC7 via mode 6 (one subset, RGBA with 7 bits + P-bit, 4-bit indices).
void encodeBc7(const Block& in, std::uint8_t* dst, const EncodeOptions& options);

} // namespace zen::io::bcn
