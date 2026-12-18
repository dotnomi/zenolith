// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <zen/core/Document.h>
#include <zen/core/Property.h>

#include <cstdint>
#include <memory>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

namespace zen::io {

/// Error while reading or writing a file. The message is worded for users.
class FormatError : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

/// Save options use the same property system as effects.
using core::Property;
using PropertySchema = core::PropertySchema;
using PropertyValues = core::PropertyValues;

struct FileTypeInfo {
    std::string id;                      ///< e.g. "png"
    std::string name;                    ///< display name in the file dialog
    std::vector<std::string> extensions; ///< lowercase, without dot; the first is the default
    std::vector<std::string> mimeTypes;
    bool supportsLayers = false;
    bool canSave = true;
};

using ByteSpan = std::span<const std::uint8_t>;
using Bytes = std::vector<std::uint8_t>;

/// A file format. Built-in formats and, later, plugins register in the FileTypeRegistry.
class FileType {
public:
    virtual ~FileType() = default;

    [[nodiscard]] virtual FileTypeInfo info() const = 0;
    /// Detection by the first bytes (magic bytes take precedence over the extension).
    [[nodiscard]] virtual bool matchesSignature(ByteSpan head) const = 0;

    /// Throws FormatError for damaged or unsupported files.
    [[nodiscard]] virtual std::unique_ptr<core::Document> load(ByteSpan data) const = 0;
    /// Formats without layers save the flattened image.
    [[nodiscard]] virtual Bytes save(const core::Document& document, const PropertyValues& options) const = 0;

    /// Describes the save options dialog; empty = no dialog.
    [[nodiscard]] virtual PropertySchema saveOptions() const { return {}; }
    /// Options completed with default values.
    [[nodiscard]] PropertyValues resolvedOptions(const PropertyValues& options) const {
        return PropertyValues::merged(saveOptions(), options);
    }
};

/// Creates a document with one layer from a contiguous BGRA buffer.
[[nodiscard]] std::unique_ptr<core::Document> documentFromPixels(core::Size size, const core::ColorBgra* pixels,
                                                                 double dpiX, double dpiY);

/// Rotates/mirrors a pixel buffer by EXIF orientation (2–8) into the normal orientation.
void applyExifOrientation(std::vector<core::ColorBgra>& pixels, core::Size& size, int orientation);

/// Like documentFromPixels, but takes over metadata and orients the image by EXIF
/// (the orientation is then set to 1, as when opening in the original ⚠︎).
[[nodiscard]] std::unique_ptr<core::Document> documentFromPixels(core::Size size, std::vector<core::ColorBgra> pixels,
                                                                 double dpiX, double dpiY, core::ImageMetadata metadata);

/// Inflate zlib data (RFC 1950); throws FormatError if damaged or larger than `limit`.
[[nodiscard]] Bytes inflateZlib(ByteSpan data, std::size_t limit = 64u << 20);
[[nodiscard]] Bytes deflateZlib(ByteSpan data);

/// Checks image dimensions from file headers before memory is allocated.
void checkImageSize(std::int64_t width, std::int64_t height);

} // namespace zen::io
