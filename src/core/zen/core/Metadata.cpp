// SPDX-License-Identifier: GPL-3.0-or-later
#include <zen/core/Metadata.h>

#include <cstddef>

namespace zen::core {

namespace {

/// Reads 16/32-bit values in the byte order of the TIFF structure, with bounds checking.
struct TiffReader {
    const std::vector<std::uint8_t>& data;
    bool little = true;

    [[nodiscard]] bool has(std::size_t pos, std::size_t n) const { return pos <= data.size() && n <= data.size() - pos; }
    [[nodiscard]] std::uint32_t u16(std::size_t p) const {
        return little ? std::uint32_t(data[p] | (data[p + 1] << 8)) : std::uint32_t((data[p] << 8) | data[p + 1]);
    }
    [[nodiscard]] std::uint32_t u32(std::size_t p) const {
        return little ? std::uint32_t(data[p]) | (std::uint32_t(data[p + 1]) << 8) | (std::uint32_t(data[p + 2]) << 16) |
                            (std::uint32_t(data[p + 3]) << 24)
                      : (std::uint32_t(data[p]) << 24) | (std::uint32_t(data[p + 1]) << 16) |
                            (std::uint32_t(data[p + 2]) << 8) | std::uint32_t(data[p + 3]);
    }
};

/// Position of the value of tag 0x0112 in IFD0, or SIZE_MAX.
std::size_t orientationOffset(const std::vector<std::uint8_t>& exif, bool& little) {
    if (exif.size() < 8) {
        return SIZE_MAX;
    }
    if (exif[0] == 'I' && exif[1] == 'I') {
        little = true;
    } else if (exif[0] == 'M' && exif[1] == 'M') {
        little = false;
    } else {
        return SIZE_MAX;
    }
    const TiffReader r{exif, little};
    const std::size_t ifd = r.u32(4);
    if (!r.has(ifd, 2)) {
        return SIZE_MAX;
    }
    const std::uint32_t count = r.u16(ifd);
    for (std::uint32_t i = 0; i < count; ++i) {
        const std::size_t entry = ifd + 2 + std::size_t(i) * 12;
        if (!r.has(entry, 12)) {
            return SIZE_MAX;
        }
        if (r.u16(entry) == 0x0112 && r.u16(entry + 2) == 3) { // SHORT, value inline
            return entry + 8;
        }
    }
    return SIZE_MAX;
}

std::uint32_t be32(const std::vector<std::uint8_t>& d, std::size_t p) {
    return (std::uint32_t(d[p]) << 24) | (std::uint32_t(d[p + 1]) << 16) | (std::uint32_t(d[p + 2]) << 8) | d[p + 3];
}

} // namespace

int exifOrientation(const std::vector<std::uint8_t>& exif) {
    bool little = true;
    const std::size_t pos = orientationOffset(exif, little);
    if (pos == SIZE_MAX) {
        return 1;
    }
    const int value = int(TiffReader{exif, little}.u16(pos));
    return value >= 1 && value <= 8 ? value : 1;
}

void resetExifOrientation(std::vector<std::uint8_t>& exif) {
    bool little = true;
    const std::size_t pos = orientationOffset(exif, little);
    if (pos != SIZE_MAX) {
        exif[pos] = little ? 1 : 0;
        exif[pos + 1] = little ? 0 : 1;
    }
}

std::string iccDescription(const std::vector<std::uint8_t>& icc) {
    if (icc.size() < 132) {
        return {};
    }
    const std::uint32_t count = be32(icc, 128);
    for (std::uint32_t i = 0; i < count && 132 + std::size_t(i + 1) * 12 <= icc.size(); ++i) {
        const std::size_t e = 132 + std::size_t(i) * 12;
        if (be32(icc, e) != 0x64657363) { // 'desc'
            continue;
        }
        const std::size_t off = be32(icc, e + 4);
        const std::size_t len = be32(icc, e + 8);
        if (off >= icc.size() || len > icc.size() - off || len < 12) {
            return {};
        }
        const std::uint32_t type = be32(icc, off);
        if (type == 0x64657363) { // v2 textDescriptionType: ASCII
            const std::size_t n = be32(icc, off + 8);
            if (n == 0 || n > len - 12) {
                return {};
            }
            std::string s(icc.begin() + std::ptrdiff_t(off + 12), icc.begin() + std::ptrdiff_t(off + 12 + n));
            while (!s.empty() && s.back() == '\0') {
                s.pop_back();
            }
            return s;
        }
        if (type == 0x6D6C7563 && len >= 28) { // 'mluc': first entry, UTF-16BE
            const std::size_t strLen = be32(icc, off + 20);
            const std::size_t strOff = be32(icc, off + 24);
            if (strOff > len || strLen > len - strOff) {
                return {};
            }
            std::string s;
            for (std::size_t k = 0; k + 1 < strLen; k += 2) {
                const unsigned c = (unsigned(icc[off + strOff + k]) << 8) | icc[off + strOff + k + 1];
                if (c < 0x80) {
                    s += char(c);
                } else if (c < 0x800) {
                    s += char(0xC0 | (c >> 6));
                    s += char(0x80 | (c & 0x3F));
                } else {
                    s += char(0xE0 | (c >> 12));
                    s += char(0x80 | ((c >> 6) & 0x3F));
                    s += char(0x80 | (c & 0x3F));
                }
            }
            return s;
        }
        return {};
    }
    return {};
}

} // namespace zen::core
