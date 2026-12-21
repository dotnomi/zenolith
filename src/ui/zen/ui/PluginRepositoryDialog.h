// SPDX-License-Identifier: GPL-3.0-or-later
// "Install from Repository…": a plugin picked from the catalogs (the official one and those the
// user added), or a GitHub repository typed in. The dialog only chooses; SettingsDialog downloads
// and installs.
#pragma once

#include <zen/ui/Dialogs.h>
#include <zen/ui/PluginSources.h>

#include <optional>
#include <vector>

class QLabel;
class QLineEdit;
class QListWidget;
class QPushButton;

namespace zen::ui {

class PluginRepositoryDialog : public ModernDialog {
    Q_OBJECT

public:
    PluginRepositoryDialog(PluginSources& sources, QWidget* parent);

    /// After the dialog was accepted: the repository to install from ("owner/name"), or empty and
    /// the plugin version picked from a catalog.
    [[nodiscard]] QString repository() const { return m_repository; }
    [[nodiscard]] const std::optional<CatalogChoice>& catalogChoice() const { return m_choice; }
    /// Reads the catalogs again (after one was added or removed).
    void reloadCatalogs();

private:
    void choose(const QString& repository);
    void chooseListed(int catalog, int plugin);
    void fillCatalogList();
    void updateButtons();
    void fitContent();

    PluginSources& m_sources;
    QString m_repository;
    std::optional<CatalogChoice> m_choice;
    std::vector<Catalog> m_loaded;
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
