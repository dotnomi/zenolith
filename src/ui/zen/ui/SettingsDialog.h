// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <zen/ui/PluginSources.h>

#include <zen/ui/DisplayProfile.h>

#include <zen/ui/Dialogs.h>
#include <zen/ui/Settings.h>
#include <zen/ui/Update.h>

#include <functional>

class QListWidget;
class QStackedWidget;

class QVBoxLayout;

namespace zen::plugins {
class PluginManager;
}

namespace zen::ui {

/// DLG-SETTINGS as in the original 5.2: page list on the left, page on the right, only "Close".
/// Changes take effect immediately (via `apply`) and are saved.
/// Without "Plugin Errors" (no plugins before 1.0).
class SettingsDialog : public ModernDialog {
    Q_OBJECT

public:
    struct Hooks {
        std::function<void(const AppSettings&)> apply;
        /// Current tool options and tool of the toolbar ("Load from Toolbar").
        std::function<tools::ToolSettings()> currentToolSettings;
        std::function<QString()> currentTool;
        /// Description of the color profile in the active image; empty = no profile.
        std::function<QString()> imageProfile;
        /// Color profile of the display (colord).
        std::function<DisplayProfile()> displayProfile;
        /// Updates page: state of the update check (may be null), "Check Now" and "Show Update".
        Updater* updater = nullptr;
        std::function<void(UpdateChannel)> checkForUpdates;
        std::function<void()> showUpdate;
        /// Plugins page: the loaded plugins (may be null: no plugins page content).
        const plugins::PluginManager* plugins = nullptr;
        /// Repositories and catalogs of plugins (may be null: install from file only).
        PluginSources* pluginSources = nullptr;
        /// Newer versions of installed plugins, by plugin ID (from the update check).
        std::map<QString, PluginUpdate> pluginUpdates;
        /// Pages of plugins, after Zenolith's own.
        struct Page {
            QString id;
            QString title;
            QString icon;
            std::function<QWidget*(QWidget*)> build;
        };
        std::vector<Page> pluginPages;
    };

    SettingsDialog(const AppSettings& settings, Hooks hooks, QWidget* parent);

    [[nodiscard]] const AppSettings& settings() const { return m_settings; }
    /// Select a page (0 = User Interface … 6 = Updates, 7 = Plugins, 8 = Diagnostics).
    void setPage(int index);
    [[nodiscard]] int pageCount() const;
    /// Where a package to install comes from: a file (both empty), a repository or a catalog.
    struct PluginOrigin {
        QString repository; ///< "owner/name"
        std::optional<CatalogChoice> catalog;
    };
    /// Installs a .zenplugin into the user's plugin folder. From a file it asks only before
    /// replacing a plugin; from a repository or catalog it always asks first, naming where the
    /// plugin comes from and whether anybody reviewed it, and remembers that for updates. For the
    /// "Install Plugin…" button and tests.
    bool installPlugin(const QString& file, const PluginOrigin& origin = {});
    /// Downloads the newest release of `repository` and installs it (asks first). `done` gets
    /// whether it was installed.
    void installFromRepository(const QString& repository, std::function<void(bool)> done = {});
    /// Downloads the version picked from a catalog and installs it (asks first).
    void installFromCatalog(const CatalogChoice& choice, std::function<void(bool)> done = {});
    /// Text of the diagnostics page (for "Copy to Clipboard").
    [[nodiscard]] QString diagnosticsText() const;

private:
    QWidget* buildInterfacePage();
    void addPortableSection(QVBoxLayout* v, QWidget* page);
    QWidget* buildCanvasPage();
    QWidget* buildPenPage();
    QWidget* buildGraphicsPage();
    QWidget* buildPluginsPage();
    QWidget* m_pluginsRestartNote = nullptr;
    QLabel* m_pluginsBusy = nullptr;
    void setPluginsBusy(const QString& text);
    QWidget* buildColorPage();
    QWidget* buildUpdatesPage();
    QWidget* buildDiagnosticsPage();
    void rebuildToolsPage();
    void changed();

    AppSettings m_settings;
    Hooks m_hooks;
    QListWidget* m_nav;
    QStackedWidget* m_pages;
    QWidget* m_toolsPage = nullptr;
    /// Diagnostics in groups. `label`, `title` and `value` stay English (copied text for bug
    /// reports); `shown` is the value in the language of the user interface.
    struct DiagnosticRow {
        const char* label;
        QString value;
        QString shown;
    };
    struct DiagnosticGroup {
        const char* title;
        QList<DiagnosticRow> rows;
    };
    QList<DiagnosticGroup> m_diagnostics;
};

} // namespace zen::ui
