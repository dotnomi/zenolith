// SPDX-License-Identifier: GPL-3.0-or-later
#include <zen/io/FileTypeRegistry.h>

#include <algorithm>
#include <cctype>
#include <string>

namespace zen::io {

namespace {

std::string lower(std::string_view s) {
    std::string out(s);
    std::ranges::transform(out, out.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return out;
}

} // namespace

void FileTypeRegistry::add(std::unique_ptr<FileType> type) { m_types.push_back(std::move(type)); }

const FileType* FileTypeRegistry::byId(std::string_view id) const {
    for (const auto& t : m_types) {
        if (t->info().id == id) {
            return t.get();
        }
    }
    return nullptr;
}

const FileType* FileTypeRegistry::byExtension(std::string_view extension) const {
    std::string ext = lower(extension);
    if (!ext.empty() && ext.front() == '.') {
        ext.erase(0, 1);
    }
    for (const auto& t : m_types) {
        const auto exts = t->info().extensions;
        if (std::ranges::find(exts, ext) != exts.end()) {
            return t.get();
        }
    }
    return nullptr;
}

const FileType* FileTypeRegistry::byPath(const std::filesystem::path& path) const {
    return byExtension(path.extension().string());
}

const FileType* FileTypeRegistry::detect(ByteSpan data, const std::filesystem::path& path) const {
    for (const auto& t : m_types) {
        if (t->matchesSignature(data)) {
            return t.get();
        }
    }
    return path.empty() ? nullptr : byPath(path);
}

FileTypeRegistry FileTypeRegistry::createDefault() {
    FileTypeRegistry registry;
    // Order as in the file type menu of the original 5.2
    registry.add(createPdnFileType());
    registry.add(createPngFileType());
    registry.add(createJpegFileType());
#ifdef ZEN_WITH_JXL
    registry.add(createJxlFileType());
#endif
#ifdef ZEN_WITH_HEIF
    registry.add(createAvifFileType());
    registry.add(createHeicFileType());
#endif
    registry.add(createWebpFileType());
    registry.add(createDdsFileType());
    registry.add(createTiffFileType());
    registry.add(createGifFileType());
    registry.add(createBmpFileType());
    registry.add(createTgaFileType());
#ifdef ZEN_WITH_JXR
    registry.add(createJxrFileType());
#endif
    return registry;
}

} // namespace zen::io
