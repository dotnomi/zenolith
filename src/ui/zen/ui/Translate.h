// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QCoreApplication>
#include <QString>

#include <string>

namespace zen::ui {

/// Translation context of all texts. Source texts are English; translations live in
/// Qt .ts files under i18n/.
inline constexpr char kTrContext[] = "zen";

/// Translates a UI text (UTF-8). `context` tells apart identical English texts that need different
/// translations (e.g. "Overlay" as layer blend mode vs. fill mode); without a translation for the
/// context, the context-free translation is used.
[[nodiscard]] inline QString tx(const char* text, const char* context = nullptr) {
    return QCoreApplication::translate(kTrContext, text, context);
}
/// Translates a text from the Qt-free libraries (tool, effect and history names, messages).
[[nodiscard]] inline QString tx(const std::string& text, const char* context = nullptr) {
    return tx(text.c_str(), context);
}
/// Marks a text for translation without translating it (for tables that are translated later
/// with tx()). tools/scripts/update_translations.py collects these texts like tx() calls.
[[nodiscard]] constexpr const char* trNoop(const char* text) { return text; }
/// For texts stored as QString in tables (actions, menus).
[[nodiscard]] inline QString tx(const QString& text, const char* context = nullptr) {
    return tx(text.toUtf8().constData(), context);
}

} // namespace zen::ui
