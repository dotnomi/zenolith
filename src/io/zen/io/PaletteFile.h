// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <zen/core/ColorBgra.h>

#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace zen::io {

/// Palette files (EDIT-17), text format as in the original:
/// one color per line as hex `AARRGGBB` (or `RRGGBB`), comments start with `;`.
/// A palette has exactly 96 colors; missing ones are filled with white, extra ones are
/// ignored ⚠︎ check the original's behavior.
inline constexpr int kPaletteSize = 96;

/// Reads the text of a palette. Throws std::runtime_error if it contains no valid color.
[[nodiscard]] std::vector<core::ColorBgra> parsePalette(std::string_view text);
[[nodiscard]] std::string formatPalette(const std::vector<core::ColorBgra>& colors);

[[nodiscard]] std::vector<core::ColorBgra> readPaletteFile(const std::filesystem::path& path);
void writePaletteFile(const std::filesystem::path& path, const std::vector<core::ColorBgra>& colors);

} // namespace zen::io
