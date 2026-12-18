// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <zen/io/FileType.h>

#include <filesystem>

namespace zen::io {

class FileTypeRegistry;

/// Thumbnail for file managers (LNX-02): loads the file, scales it down to at most
/// `maxSize` pixels per side and returns a 32-bit PNG. Throws FormatError.
[[nodiscard]] Bytes renderThumbnail(const FileTypeRegistry& registry, const std::filesystem::path& path, int maxSize);

} // namespace zen::io
