// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// Shared building blocks of the save dialogs (recorded from the original 5.2):
// "Bit depth", "Quantization algorithm", "Dithering level", "Transparency threshold".

#include <zen/core/Quantize.h>
#include <zen/io/FileType.h>

#include <cstdint>
#include <vector>

namespace zen::io::saveopt {

/// "Bit depth" choice with "Auto-detect" as the first entry (value 0).
[[nodiscard]] Property bitDepth(const std::vector<int>& depths);
/// Chosen bit depth; 0 = automatic.
[[nodiscard]] int chosenDepth(const PropertyValues& v, const std::vector<int>& depths);
/// Entries of the bit depth choice that use a palette (for enabledFor).
[[nodiscard]] std::vector<int> indexedEntries(const std::vector<int>& depths);

/// "Quantization algorithm", "Dithering level" and optionally "Transparency threshold".
/// enabledFor: entries of a choice `choiceId` they apply to (empty = always).
void addQuantizer(PropertySchema& schema, bool threshold, const std::string& choiceId = {},
                  const std::vector<int>& enabledFor = {});

[[nodiscard]] core::QuantizeOptions quantizeOptions(const PropertyValues& v, int maxColors, bool transparency);

/// "Convert to sRGB" (Zenolith works in sRGB throughout ⚠︎).
[[nodiscard]] Property convertToSrgb();

/// Packs the palette indices of a row at 1/2/4/8 bits, most significant bits first (PNG, BMP, TIFF).
void packIndices(const std::uint8_t* indices, int width, int bits, std::uint8_t* out);
/// Bytes of a packed row.
[[nodiscard]] inline std::size_t packedRowBytes(int width, int bits) { return (std::size_t(width) * std::size_t(bits) + 7) / 8; }

/// Composite the image onto white (for formats without alpha).
void flattenOnWhite(std::vector<core::ColorBgra>& pixels);

} // namespace zen::io::saveopt
