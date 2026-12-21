// SPDX-License-Identifier: GPL-3.0-or-later
// Building blocks, dialogs and drawing for plugins: the plugin API's user interface, made from
// Zenolith's own widgets so that plugins need no toolkit of their own.
#pragma once

#include <zen/plugins/Host.h>

#include <QString>

class QWidget;

namespace zen::ui {

/// Fills in the building block, dialog and drawing functions of the plugin API.
void fillPluginUi(zen_host_table& table);

/// A column filled by a plugin's build callback.
[[nodiscard]] QWidget* buildPluginContent(zen_build_fn build, void* user, QWidget* parent);

/// zen_run_dialog: a modal dialog over `parent`.
int runPluginDialog(QWidget* parent, const QString& title, zen_build_fn build, void* user, const QString& ok);

} // namespace zen::ui
