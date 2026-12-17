// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <zen/io/FileType.h>

#include <filesystem>

namespace zen::io {

/// Reads a whole file. Throws FormatError with a user-readable message.
[[nodiscard]] Bytes readFile(const std::filesystem::path& path);

/// Writes atomically: temporary file in the target folder → fsync → rename.
/// An existing file stays unchanged on errors.
void writeFileAtomic(const std::filesystem::path& path, ByteSpan data);

} // namespace zen::io
