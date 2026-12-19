// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QString>
#include <QStringList>

namespace zen::ui {

/// Available languages (codes); English is the source language.
[[nodiscard]] QStringList availableLanguages();
/// The system language if available, otherwise English.
[[nodiscard]] QString systemLanguage();
/// Installs the translation for `code` (also for texts from the core). Affects all texts created
/// afterwards; like in the original, changing it at runtime requires a restart.
/// Returns the number of loaded translations (0 for English).
int installLanguage(const QString& code);
/// Code of the installed language ("en" while no translation is loaded).
[[nodiscard]] QString currentLanguage();

} // namespace zen::ui
