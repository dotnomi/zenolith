// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <zen/core/Document.h>

#include <cstdint>
#include <map>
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

/// Description of an adjustable value (seed of the property system).
/// Save options and later effect parameters generate their dialogs from it.
struct PropertyInfo {
    std::string id;
    std::string label;
    int minimum = 0;
    int maximum = 100;
    int defaultValue = 0;
};

using PropertySchema = std::vector<PropertyInfo>;
using PropertyValues = std::map<std::string, int>;

[[nodiscard]] int propertyValue(const PropertySchema& schema, const PropertyValues& values, const std::string& id);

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
};

/// Creates a document with one layer from a contiguous BGRA buffer.
[[nodiscard]] std::unique_ptr<core::Document> documentFromPixels(core::Size size, const core::ColorBgra* pixels,
                                                                 double dpiX, double dpiY);

/// Checks image dimensions from file headers before memory is allocated.
void checkImageSize(std::int64_t width, std::int64_t height);

} // namespace zen::io
