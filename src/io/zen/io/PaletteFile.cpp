// SPDX-License-Identifier: GPL-3.0-or-later
#include <zen/io/PaletteFile.h>

#include <zen/io/FileAccess.h>

#include <charconv>
#include <cstdio>
#include <stdexcept>

namespace zen::io {

namespace {

std::string_view trim(std::string_view s) {
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t' || s.front() == '\r' || s.front() == '\xef' ||
                          s.front() == '\xbb' || s.front() == '\xbf')) {
        s.remove_prefix(1);
    }
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r')) {
        s.remove_suffix(1);
    }
    return s;
}

} // namespace

std::vector<core::ColorBgra> parsePalette(std::string_view text) {
    std::vector<core::ColorBgra> colors;
    int valid = 0;
    while (!text.empty()) {
        const auto end = text.find('\n');
        std::string_view line = text.substr(0, end);
        text = end == std::string_view::npos ? std::string_view{} : text.substr(end + 1);
        if (const auto comment = line.find(';'); comment != std::string_view::npos) {
            line = line.substr(0, comment);
        }
        line = trim(line);
        if (line.empty()) {
            continue;
        }
        if (line.size() != 6 && line.size() != 8) {
            continue; // unknown line: skip it like the original ⚠︎
        }
        std::uint32_t value = 0;
        const auto [ptr, ec] = std::from_chars(line.data(), line.data() + line.size(), value, 16);
        if (ec != std::errc{} || ptr != line.data() + line.size()) {
            continue;
        }
        if (line.size() == 6) {
            value |= 0xFF000000u;
        }
        ++valid;
        if (static_cast<int>(colors.size()) < kPaletteSize) {
            colors.push_back(core::ColorBgra::fromRgba(std::uint8_t(value >> 16), std::uint8_t(value >> 8),
                                                       std::uint8_t(value), std::uint8_t(value >> 24)));
        }
    }
    if (valid == 0) {
        throw std::runtime_error("The file contains no palette colors.");
    }
    colors.resize(kPaletteSize, core::ColorBgra::white());
    return colors;
}

std::string formatPalette(const std::vector<core::ColorBgra>& colors) {
    std::string out = "; Palette – one color per line in AARRGGBB format (hexadecimal)\n; Lines starting with ; are comments.\n";
    char line[16];
    for (int i = 0; i < kPaletteSize; ++i) {
        const core::ColorBgra c = i < static_cast<int>(colors.size()) ? colors[static_cast<std::size_t>(i)]
                                                                       : core::ColorBgra::white();
        std::snprintf(line, sizeof line, "%02X%02X%02X%02X\n", c.a, c.r, c.g, c.b);
        out += line;
    }
    return out;
}

std::vector<core::ColorBgra> readPaletteFile(const std::filesystem::path& path) {
    const Bytes bytes = readFile(path);
    return parsePalette(std::string_view(reinterpret_cast<const char*>(bytes.data()), bytes.size()));
}

void writePaletteFile(const std::filesystem::path& path, const std::vector<core::ColorBgra>& colors) {
    const std::string text = formatPalette(colors);
    writeFileAtomic(path, ByteSpan(reinterpret_cast<const std::uint8_t*>(text.data()), text.size()));
}

} // namespace zen::io
