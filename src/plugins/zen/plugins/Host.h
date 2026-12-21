// SPDX-License-Identifier: GPL-3.0-or-later
// Inside the plugin host: the state behind a zen_plugin and helpers for the functions plugins
// call. Not part of the API.
#pragma once

#include "host_table.h"

#include <zen/core/Document.h>
#include <zen/plugins/Contributions.h>

#include <QByteArray>
#include <QCoreApplication>
#include <QHash>
#include <QString>

#include <algorithm>
#include <cstddef>
#include <cstring>
#include <memory>

struct zen_plugin {
    QByteArray id;
    QByteArray directory;
    /// What the plugin registers during zen_plugin_init; null afterwards.
    zen::plugins::Contributions* pending = nullptr;
    /// Everything the active plugins add (after zen_plugin_init), for zen_subscribe later on.
    zen::plugins::Contributions* contributions = nullptr;
    /// Strings returned to the plugin stay valid until the same key is asked for again.
    QHash<QByteArray, QByteArray> strings;
};

namespace zen::plugins::host {

[[nodiscard]] inline QString tx(const char* text) { return QCoreApplication::translate("zen", text); }
[[nodiscard]] inline QString fromC(const char* text) { return text ? QString::fromUtf8(text) : QString(); }

/// Logs that a plugin used the API wrongly (always, not only with --plugin-dev).
void warn(const zen_plugin* plugin, const QString& message);
/// Registering is only possible during zen_plugin_init; logs and returns false otherwise.
[[nodiscard]] bool canRegister(zen_plugin* plugin, const char* function);

/// Copies a description struct of the plugin: fields the plugin's header did not know stay zero.
/// Returns false (and logs) if it is smaller than `minimal` (the size in API 1.0) or NULL.
template <typename Desc>
bool copyDesc(const zen_plugin* plugin, const Desc* source, std::size_t minimal, Desc* target, const char* what) {
    *target = Desc{};
    if (!source || source->size < minimal) {
        warn(plugin, QStringLiteral("%1: the description is missing or too small (size %2)")
                         .arg(QLatin1String(what))
                         .arg(source ? source->size : 0));
        return false;
    }
    std::memcpy(static_cast<void*>(target), source, std::min<std::size_t>(source->size, sizeof(Desc)));
    target->size = sizeof(Desc);
    return true;
}

/// Size of a struct up to and including `member` (the size of a description in API 1.0).
#define ZEN_SIZE_UP_TO(type, member) (offsetof(type, member) + sizeof(((type*)nullptr)->member))

/// Plugin-relative icon path → absolute path; names of built-in icons stay as they are.
[[nodiscard]] QString iconPath(const zen_plugin* plugin, const char* icon);

void fillBasics(zen_host_table& table);
void fillEffects(zen_host_table& table);
void fillDocuments(zen_host_table& table);
void fillFormats(zen_host_table& table);
void fillCommands(zen_host_table& table);
void fillTools(zen_host_table& table);
/// True while a callback of a plugin tool runs (the canvas must not finish that tool then).
[[nodiscard]] bool insideToolCallback();

/// Language of the user interface, for zen_language and zen_tr (set by the user interface).
void setLanguage(const QString& code);
[[nodiscard]] QString currentLanguage();

/// Takes over a document the plugin created (zen_document_create); null for any other.
[[nodiscard]] std::unique_ptr<core::Document> takeDocument(zen_document* document);
/// zen_document_begin_edit / end_edit on a document of Zenolith: the edit becomes one history
/// step (`keep`) or is undone.
bool beginEdit(core::Document* document, const QString& name);
bool endEdit(core::Document* document, bool keep);
[[nodiscard]] bool editing(const core::Document* document);

/// The functions of the user interface (zen_ui) fill in their part of the table.
using TableFiller = void (*)(zen_host_table& table);
void setUiFiller(TableFiller filler);
void refreshHostTable();
[[nodiscard]] TableFiller uiFiller();

} // namespace zen::plugins::host
