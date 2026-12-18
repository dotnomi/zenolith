// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace zen::core {

/// Embedded image metadata that is read when opening and written again when saving.
/// The pixels stay unchanged in their color space (as observed in the original ⚠︎);
/// only the display converts with the profile.
struct ImageMetadata {
    /// ICC color profile (complete profile file); empty = sRGB assumed.
    std::vector<std::uint8_t> iccProfile;
    /// EXIF as a TIFF structure (starts with "II*\0" or "MM\0*", without the "Exif\0\0" prefix).
    std::vector<std::uint8_t> exif;
    /// XMP packet (UTF-8 XML).
    std::string xmp;

    [[nodiscard]] bool empty() const { return iccProfile.empty() && exif.empty() && xmp.empty(); }
    bool operator==(const ImageMetadata&) const = default;
};

/// Reads the EXIF orientation (tag 0x0112, 1–8); 1 if missing or broken.
[[nodiscard]] int exifOrientation(const std::vector<std::uint8_t>& exif);
/// Sets an existing EXIF orientation to 1 (after rotating on open).
void resetExifOrientation(std::vector<std::uint8_t>& exif);
/// Description of the ICC profile (tag 'desc', v2 and v4 'mluc'); empty if not readable.
[[nodiscard]] std::string iccDescription(const std::vector<std::uint8_t>& icc);

} // namespace zen::core
