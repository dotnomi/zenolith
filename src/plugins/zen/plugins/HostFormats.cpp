// SPDX-License-Identifier: GPL-3.0-or-later
// File formats of plugins (plugin API: "File formats").
#include "Host.h"

#include <zen/io/FileType.h>

#include <memory>

struct zen_error {
    std::string message;
};

struct zen_output {
    zen::io::Bytes bytes;
};

namespace zen::plugins::host {

namespace {

constexpr std::size_t kMaxOutput = std::size_t(4) << 30; // 4 GiB

std::vector<std::string> list(const char* const* items) {
    std::vector<std::string> out;
    for (std::size_t i = 0; items && items[i] && i < 64; ++i) {
        if (*items[i]) {
            out.emplace_back(items[i]);
        }
    }
    return out;
}

std::string lower(std::string text) {
    for (char& c : text) {
        c = char(std::tolower(static_cast<unsigned char>(c)));
    }
    return text;
}

class PluginFileType final : public io::FileType {
public:
    PluginFileType(io::FileTypeInfo info, const zen_file_type_desc& desc, std::string pluginId)
        : m_info(std::move(info)), m_desc(desc), m_pluginId(std::move(pluginId)) {
        if (m_desc.describe_options) {
            m_desc.describe_options(m_desc.user, reinterpret_cast<zen_properties*>(&m_options));
        }
    }

    [[nodiscard]] io::FileTypeInfo info() const override { return m_info; }

    [[nodiscard]] bool matchesSignature(io::ByteSpan head) const override {
        return m_desc.matches && !head.empty() && m_desc.matches(m_desc.user, head.data(), head.size()) != 0;
    }

    [[nodiscard]] std::unique_ptr<core::Document> load(io::ByteSpan data) const override {
        zen_error error;
        zen_document* loaded = m_desc.load(m_desc.user, data.data(), data.size(), &error);
        std::unique_ptr<core::Document> document = takeDocument(loaded);
        if (!document) {
            throw io::FormatError(error.message.empty() ? tx("The plugin %1 could not read the file.")
                                                              .arg(QString::fromStdString(m_pluginId))
                                                              .toStdString()
                                                        : error.message);
        }
        if (document->layerCount() == 0) {
            core::Layer layer;
            layer.name = "Background";
            layer.surface = core::TiledSurface(document->size());
            document->addLayer(std::move(layer));
        }
        document->history().setClean();
        return document;
    }

    [[nodiscard]] io::Bytes save(const core::Document& document, const io::PropertyValues& options) const override {
        if (!m_desc.save) {
            throw io::FormatError(tx("This file type can only be opened.").toStdString());
        }
        zen_output output;
        zen_error error;
        const io::PropertyValues resolved = resolvedOptions(options);
        const int32_t result = m_desc.save(m_desc.user, reinterpret_cast<const zen_document*>(&document),
                                           reinterpret_cast<const zen_values*>(&resolved), &output, &error);
        if (result != 0) {
            throw io::FormatError(error.message.empty() ? tx("The plugin %1 could not save the file.")
                                                              .arg(QString::fromStdString(m_pluginId))
                                                              .toStdString()
                                                        : error.message);
        }
        return std::move(output.bytes);
    }

    [[nodiscard]] io::PropertySchema saveOptions() const override { return m_options; }

private:
    io::FileTypeInfo m_info;
    zen_file_type_desc m_desc;
    std::string m_pluginId;
    io::PropertySchema m_options;
};

int32_t registerFileType(zen_plugin* plugin, const zen_file_type_desc* source) {
    if (!canRegister(plugin, "zen_register_file_type")) {
        return -1;
    }
    zen_file_type_desc desc;
    if (!copyDesc(plugin, source, ZEN_SIZE_UP_TO(zen_file_type_desc, user), &desc, "zen_register_file_type")) {
        return -1;
    }
    io::FileTypeInfo info;
    info.id = contributionId(QString::fromUtf8(plugin->id), fromC(desc.id)).toStdString();
    info.name = desc.name ? desc.name : "";
    for (const std::string& e : list(desc.extensions)) {
        info.extensions.push_back(lower(e));
    }
    info.mimeTypes = list(desc.mime_types);
    info.supportsLayers = desc.supports_layers != 0;
    info.canSave = desc.save != nullptr;
    if (!desc.id || !*desc.id || info.name.empty() || info.extensions.empty() || !desc.load) {
        warn(plugin, QStringLiteral("zen_register_file_type: id, name, extensions and load are required"));
        return -1;
    }
    for (const auto& existing : plugin->pending->fileTypes) {
        if (existing->info().id == info.id) {
            warn(plugin, QStringLiteral("zen_register_file_type: the ID %1 is used twice").arg(fromC(desc.id)));
            return -1;
        }
    }
    plugin->pending->fileTypes.push_back(
        std::make_unique<PluginFileType>(std::move(info), desc, plugin->id.toStdString()));
    return 0;
}

void errorSet(zen_error* error, const char* message) {
    if (error) {
        error->message = message ? message : "";
    }
}

int32_t outputWrite(zen_output* output, const void* data, size_t size) {
    if (!output || (!data && size > 0) || output->bytes.size() + size > kMaxOutput) {
        return -1;
    }
    const auto* bytes = static_cast<const std::uint8_t*>(data);
    output->bytes.insert(output->bytes.end(), bytes, bytes + size);
    return 0;
}

/// Gives Zenolith's registry a file type a plugin owns.
class Borrowed final : public io::FileType {
public:
    explicit Borrowed(const io::FileType& type) : m_type(type) {}
    [[nodiscard]] io::FileTypeInfo info() const override { return m_type.info(); }
    [[nodiscard]] bool matchesSignature(io::ByteSpan head) const override { return m_type.matchesSignature(head); }
    [[nodiscard]] std::unique_ptr<core::Document> load(io::ByteSpan data) const override { return m_type.load(data); }
    [[nodiscard]] io::Bytes save(const core::Document& d, const io::PropertyValues& o) const override { return m_type.save(d, o); }
    [[nodiscard]] io::PropertySchema saveOptions() const override { return m_type.saveOptions(); }

private:
    const io::FileType& m_type;
};

} // namespace

void fillFormats(zen_host_table& t) {
    t.zen_register_file_type = registerFileType;
    t.zen_error_set = errorSet;
    t.zen_output_write = outputWrite;
}

} // namespace zen::plugins::host

namespace zen::plugins {

std::unique_ptr<io::FileType> borrowFileType(const io::FileType& type) { return std::make_unique<host::Borrowed>(type); }

} // namespace zen::plugins
