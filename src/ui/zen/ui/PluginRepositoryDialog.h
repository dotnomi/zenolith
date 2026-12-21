// SPDX-License-Identifier: GPL-3.0-or-later
// "Install from Repository…": a GitHub repository typed in, or one picked from the catalogs the
// user added. The dialog only chooses; SettingsDialog downloads and installs.
#pragma once

#include <zen/ui/Dialogs.h>

class QLabel;
class QLineEdit;
class QListWidget;
class QPushButton;

namespace zen::ui {

class PluginSources;

class PluginRepositoryDialog : public ModernDialog {
    Q_OBJECT

public:
    PluginRepositoryDialog(PluginSources& sources, QWidget* parent);

    /// The repository to install from ("owner/name") after the dialog was accepted.
    [[nodiscard]] QString repository() const { return m_repository; }
    /// Reads the catalogs again (after one was added or removed).
    void reloadCatalogs();

private:
    void choose(const QString& repository);
    void updateButtons();
    void fitContent();

    PluginSources& m_sources;
    QString m_repository;
    QLineEdit* m_field;
    QPushButton* m_install;
    QListWidget* m_plugins;
    QPushButton* m_installSelected;
    QListWidget* m_catalogs;
    QLineEdit* m_newCatalog;
    QLabel* m_catalogState;
    int m_loads = 0;
};

} // namespace zen::ui
