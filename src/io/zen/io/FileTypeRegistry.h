// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <zen/io/FileType.h>

#include <filesystem>
#include <memory>
#include <string_view>
#include <vector>

namespace zen::io {

/// Maps extensions and signatures to formats. Extension point of the future plugin API.
class FileTypeRegistry {
public:
    void add(std::unique_ptr<FileType> type);

    [[nodiscard]] const std::vector<std::unique_ptr<FileType>>& all() const { return m_types; }
    [[nodiscard]] const FileType* byId(std::string_view id) const;
    [[nodiscard]] const FileType* byExtension(std::string_view extension) const;
    [[nodiscard]] const FileType* byPath(const std::filesystem::path& path) const;
    /// Signature first, extension as fallback.
    [[nodiscard]] const FileType* detect(ByteSpan data, const std::filesystem::path& path = {}) const;

    /// Registry with all built-in formats in the original's order.
    [[nodiscard]] static FileTypeRegistry createDefault();

private:
    std::vector<std::unique_ptr<FileType>> m_types;
};

std::unique_ptr<FileType> createPngFileType();
std::unique_ptr<FileType> createJpegFileType();
std::unique_ptr<FileType> createBmpFileType();
std::unique_ptr<FileType> createPdnFileType();
std::unique_ptr<FileType> createDdsFileType();
std::unique_ptr<FileType> createGifFileType();
std::unique_ptr<FileType> createTgaFileType();
std::unique_ptr<FileType> createTiffFileType();
std::unique_ptr<FileType> createWebpFileType();
// Only built when the library is found (ZEN_WITH_HEIF, ZEN_WITH_JXL, ZEN_WITH_JXR)
std::unique_ptr<FileType> createAvifFileType();
std::unique_ptr<FileType> createHeicFileType();
std::unique_ptr<FileType> createJxlFileType();
std::unique_ptr<FileType> createJxrFileType();

} // namespace zen::io
