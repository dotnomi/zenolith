// SPDX-License-Identifier: GPL-3.0-or-later
// Finds, checks and loads plugins (shared libraries with the C API of sdk/include/zenolith/plugin.h).
//
// A plugin is either a folder <plugins>/<id>/ with manifest.json and lib/<arch>/<library>, or a
// single <name>.so directly in a plugins folder (for development). Before a plugin is loaded,
// its imports are read from the file: functions the API removed or that are internal refuse the
// plugin, deprecated ones are listed with their replacement and how many releases are left.
// Plugins the user turned off, or that were running when Zenolith crashed, are not loaded.
#pragma once

#include <zen/plugins/Contributions.h>

#include <QString>
#include <QStringList>

#include <memory>
#include <optional>
#include <string>
#include <vector>

struct zen_plugin;

namespace zen::plugins {

/// A deprecated part of the API that a plugin uses.
struct DeprecatedUse {
    QString name;
    QString replacement;      ///< empty = none
    QString reason;
    QString deprecatedRelease;
    int releasesLeft = 0;     ///< stable releases until it may be removed; 0 = with the next major API
    bool atRunTime = false;   ///< noticed when called, not from the file
};

/// ZEN_PLUGIN_PATH (folders separated by ':') if set; otherwise the plugins folder of the user
/// (~/.local/share/zenolith/plugins) and the one for all users (<libdir>/zenolith/plugins).
[[nodiscard]] QStringList defaultPluginDirectories();

/// Where an installed plugin came from: `directory`/source.json, written when it is installed.
struct PluginSource {
    QString repository; ///< GitHub repository ("owner/name") it was installed from, if any
    QString catalog;    ///< address of the catalog it was installed from, if any
    QString sha256;     ///< checksum of the installed package (lower-case hex), if known
    bool closedSource = false; ///< the catalog says its source code is not public
};
/// source.json of `directory`; fields that are missing or invalid stay empty.
[[nodiscard]] PluginSource readSource(const QString& directory);
bool writeSource(const QString& directory, const PluginSource& source);

/// A plugin version a catalog withdrew (its "blocked" list), saved until the catalog is read again.
struct BlockedPlugin {
    QString id;      ///< plugin ID; with `version` empty: every version
    QString version;
    QString sha256;  ///< instead of id/version: this package
    QString reason;  ///< as the catalog gives it
    /// Catalog that blocked it: it only applies to plugins installed from there. Empty: the
    /// official catalog, which applies to every plugin.
    QString catalog;
};

struct PluginRecord {
    enum class Status {
        Active,             ///< loaded and started
        Disabled,           ///< turned off by the user
        DisabledAfterCrash, ///< Zenolith crashed while it was running
        Off,                ///< plugins are turned off (--no-plugins)
        Failed,             ///< could not be loaded or started (see error)
        Incompatible,       ///< built for another API version or computer (see error)
        Blocked,            ///< withdrawn by a catalog (see error)
    };

    QString id;
    QString name;
    QString version;
    QString author;
    QString license;
    QString homepage;
    QString description;
    /// GitHub repository ("owner/name") it was installed from (source.json), empty otherwise.
    QString repository;
    QString catalog;      ///< address of the catalog it was installed from (source.json)
    QString packageSha256; ///< checksum of the installed package (source.json)
    bool closedSource = false;
    QString directory; ///< folder of the plugin (for a single file: the plugins folder)
    QString library;   ///< path of the shared library
    bool system = false; ///< installed for all users
    int apiMajor = 0;
    int apiMinor = 0;
    Status status = Status::Failed;
    QString error; ///< why it is not active (translated)
    QString contributions; ///< what it adds, e.g. "2 effects" (translated); empty = nothing
    std::vector<DeprecatedUse> deprecated;
};

/// What PluginManager loads and how.
struct PluginOptions {
    /// Folders to search, in order: an ID found twice is loaded from the first folder only.
    QStringList directories = defaultPluginDirectories();
    bool enabled = true;   ///< false: --no-plugins
    bool developer = false; ///< --plugin-dev: debug messages, deprecated calls in the log every time
    /// For tests: additional deprecated or removed functions.
    std::vector<DeprecatedUse> extraDeprecated;
    struct Removed {
        QString name, replacement, removedIn;
    };
    std::vector<Removed> extraRemoved;
};

class PluginManager {
public:
    using Options = PluginOptions;

    [[nodiscard]] static QStringList defaultDirectories() { return defaultPluginDirectories(); }
    [[nodiscard]] static QString userDirectory();

    explicit PluginManager(Options options = {});
    ~PluginManager();
    PluginManager(const PluginManager&) = delete;
    PluginManager& operator=(const PluginManager&) = delete;

    /// Finds all plugins and loads those that may run. Call once.
    void loadAll();
    /// Calls zen_plugin_shutdown of every active plugin. Libraries stay loaded until exit.
    void shutdown();

    [[nodiscard]] const std::vector<PluginRecord>& plugins() const { return m_records; }
    /// Everything the active plugins add.
    [[nodiscard]] const Contributions& contributions() const { return m_contributions; }
    [[nodiscard]] int activeCount() const;
    /// "id version" of the active plugins, for crash reports and diagnostics.
    [[nodiscard]] QStringList activeSummary() const;

    /// The plugin a code address belongs to (empty = none).
    [[nodiscard]] QString pluginAt(const void* address) const;
    /// A plugin called a deprecated function (from libzenolith-plugin).
    void deprecatedCalled(const char* name, const void* caller);

    // Saved per user (QSettings, group "plugins"); take effect at the next start.
    [[nodiscard]] static bool isEnabled(const QString& id);
    /// Turning a plugin on again also forgets that it crashed.
    static void setEnabled(const QString& id, bool enabled);
    [[nodiscard]] static bool crashed(const QString& id);
    static void markCrashed(const QString& id);
    /// True the first time it is asked for this plugin and function: for the one notice that a
    /// deprecated function the plugin uses can be removed after the next stable release.
    [[nodiscard]] static bool takeRemovalNotice(const QString& id, const QString& function);

    /// Versions the catalogs withdrew. Blocked plugins are not loaded and cannot be turned on.
    [[nodiscard]] static std::vector<BlockedPlugin> blockedPlugins();
    static void setBlockedPlugins(const std::vector<BlockedPlugin>& blocked);
    /// Why `record` is blocked (the catalog's reason, or a general one); nullopt if it is not.
    [[nodiscard]] static std::optional<QString> blockReason(const PluginRecord& record);

    /// The plugin whose library appears in a crash stack (lines of backtrace_symbols with the
    /// path of each library), judged by the plugin folders. Empty = none.
    [[nodiscard]] static QString pluginInStack(const QString& stack, const QStringList& directories = defaultDirectories());

private:
    struct Loaded;
    void discover();
    void load(PluginRecord& record, Loaded& loaded);
    bool checkImports(PluginRecord& record);

    Options m_options;
    std::vector<PluginRecord> m_records;
    Contributions m_contributions;
    std::vector<std::unique_ptr<Loaded>> m_loaded; ///< parallel to m_records
    bool m_shutDown = false;
};

/// Text of a status for the user interface (translated).
[[nodiscard]] QString statusText(PluginRecord::Status status);

} // namespace zen::plugins
