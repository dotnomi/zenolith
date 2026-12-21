// SPDX-License-Identifier: GPL-3.0-or-later
#include <zen/plugins/PluginManager.h>

#include <zen/plugins/ApiData.h>
#include <zen/plugins/ElfImports.h>

#include "Host.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSet>
#include <QSettings>
#include <QStandardPaths>

#include <algorithm>
#include <cstddef>
#include <cstring>
#include <dlfcn.h>

namespace zen::plugins {

namespace {

QString tx(const char* text) { return QCoreApplication::translate("zen", text); }

/// Display name of the program, for messages.
QString programName() { return QStringLiteral(ZEN_PLUGIN_PROJECT_NAME); }

PluginManager* g_manager = nullptr;

constexpr const char* kSettingsDisabled = "plugins/disabled";
constexpr const char* kSettingsCrashed = "plugins/crashed";
constexpr const char* kSettingsNotified = "plugins/notified";
/// The plugin whose zen_plugin_init is running: still set at the next start = it crashed there.
constexpr const char* kSettingsStarting = "plugins/starting";
constexpr const char* kSettingsBlocked = "plugins/blocked";

// --- Functions of Zenolith for plugins (behind libzenolith-plugin) --------------------------------

void hostDeprecatedCalled(const char* name, const void* caller) {
    if (g_manager) {
        g_manager->deprecatedCalled(name, caller);
    }
}

void hostApiVersion(uint32_t* major, uint32_t* minor) {
    if (major) {
        *major = uint32_t(api::kMajor);
    }
    if (minor) {
        *minor = uint32_t(api::kMinor);
    }
}

const char* hostVersion() { return ZEN_PLUGIN_HOST_VERSION; }

bool g_developer = false;

void hostLog(zen_plugin* plugin, zen_log_level level, const char* message) {
    const QString who = plugin ? QString::fromUtf8(plugin->id) : QStringLiteral("?");
    const QString text = QString::fromUtf8(message ? message : "");
    switch (level) {
    case ZEN_LOG_DEBUG:
        if (g_developer) {
            qInfo().noquote() << "plugin" << who << "(debug):" << text;
        }
        break;
    case ZEN_LOG_INFO:
        qInfo().noquote() << "plugin" << who << ":" << text;
        break;
    case ZEN_LOG_WARNING:
        qWarning().noquote() << "plugin" << who << ":" << text;
        break;
    default:
        qCritical().noquote() << "plugin" << who << ":" << text;
        break;
    }
}

const char* hostDirectory(zen_plugin* plugin) { return plugin ? plugin->directory.constData() : nullptr; }

host::TableFiller g_uiFiller = nullptr;

} // namespace

namespace host {

void warn(const zen_plugin* plugin, const QString& message) {
    qWarning().noquote() << QStringLiteral("plugin") << (plugin ? QString::fromUtf8(plugin->id) : QStringLiteral("?"))
                         << QStringLiteral("misuses the API:") << message;
}

bool canRegister(zen_plugin* plugin, const char* function) {
    if (!plugin || !plugin->pending) {
        warn(plugin, QStringLiteral("%1 only works during zen_plugin_init").arg(QLatin1String(function)));
        return false;
    }
    return true;
}

QString iconPath(const zen_plugin* plugin, const char* icon) {
    const QString name = fromC(icon);
    if (name.isEmpty() || !plugin) {
        return name;
    }
    if (name.endsWith(QLatin1String(".svg"), Qt::CaseInsensitive) && !name.contains(QLatin1String(".."))) {
        return QDir::cleanPath(QString::fromUtf8(plugin->directory) + u'/' + name);
    }
    return name;
}

void fillBasics(zen_host_table& t) {
    t.deprecated_called = hostDeprecatedCalled;
    t.zen_api_version = hostApiVersion;
    t.zen_host_version = hostVersion;
    t.zen_log = hostLog;
    t.zen_plugin_directory = hostDirectory;
}

void setUiFiller(TableFiller filler) {
    g_uiFiller = filler;
    refreshHostTable(); // plugins loaded before the window now reach its functions
}
TableFiller uiFiller() { return g_uiFiller; }

} // namespace host

namespace {

/// One table for all plugins; filled again when the user interface adds its functions.
const zen_host_table* hostTable() {
    static zen_host_table table{};
    static bool filled = false;
    if (filled) {
        return &table;
    }
    filled = true;
    table.size = sizeof(zen_host_table);
    host::fillBasics(table);
    host::fillEffects(table);
    host::fillDocuments(table);
    host::fillFormats(table);
    host::fillCommands(table);
    host::fillTools(table);
    if (host::uiFiller()) {
        host::uiFiller()(table);
    }
    return &table;
}

} // namespace

namespace host {

void refreshHostTable() {
    auto* table = const_cast<zen_host_table*>(hostTable());
    if (g_uiFiller) {
        g_uiFiller(*table);
    }
}

} // namespace host

namespace {

const QRegularExpression& idPattern() {
    static const QRegularExpression pattern(QStringLiteral("^[A-Za-z0-9][A-Za-z0-9._-]*$"));
    return pattern;
}

QStringList settingsList(const char* key) { return QSettings().value(QLatin1String(key)).toStringList(); }

void setSettingsList(const char* key, QStringList list) {
    list.removeDuplicates();
    QSettings settings;
    if (list.isEmpty()) {
        settings.remove(QLatin1String(key));
    } else {
        settings.setValue(QLatin1String(key), list);
    }
}

/// Why a plugin built for API major.minor cannot run here.
QString apiMismatch(int major, int minor) {
    const QString wanted = QStringLiteral("%1.%2").arg(major).arg(minor);
    const QString here = QStringLiteral("%1.%2").arg(api::kMajor).arg(api::kMinor);
    return major != api::kMajor
               ? tx("The plugin is made for plugin API %1; this version of %3 has plugin API %2.").arg(wanted, here, programName())
               : tx("The plugin needs a newer version of %3 (plugin API %1; this one has %2).").arg(wanted, here, programName());
}

/// Minimal size of zen_plugin_info in API 1.0 (all fields of 1.0).
constexpr std::size_t kInfoSize10 = offsetof(zen_plugin_info, description) + sizeof(const char*);

QString fromC(const char* text) { return text ? QString::fromUtf8(text) : QString(); }

} // namespace

struct PluginManager::Loaded {
    void* handle = nullptr;
    std::unique_ptr<zen_plugin> plugin;
    void (*shutdown)(zen_plugin*) = nullptr;
    QString canonicalLibrary;
    QSet<QString> warnedDeprecated;
};

QString statusText(PluginRecord::Status status) {
    switch (status) {
    case PluginRecord::Status::Active:
        return tx("Active");
    case PluginRecord::Status::Disabled:
        return tx("Turned off");
    case PluginRecord::Status::DisabledAfterCrash:
        return tx("Turned off after a crash");
    case PluginRecord::Status::Off:
        return tx("Plugins turned off");
    case PluginRecord::Status::Failed:
        return tx("Failed");
    case PluginRecord::Status::Incompatible:
        return tx("Incompatible");
    case PluginRecord::Status::Blocked:
        return tx("Blocked");
    }
    return {};
}

PluginSource readSource(const QString& directory) {
    QFile file(directory + QStringLiteral("/source.json"));
    if (!file.open(QIODevice::ReadOnly) || file.size() > 4096) {
        return {};
    }
    const QJsonObject o = QJsonDocument::fromJson(file.readAll()).object();
    static const QRegularExpression repositoryPattern(QStringLiteral("^[A-Za-z0-9_.-]+/[A-Za-z0-9_.-]+$"));
    static const QRegularExpression sumPattern(QStringLiteral("^[0-9a-f]{64}$"));
    PluginSource source;
    source.repository = o.value(QLatin1String("repository")).toString();
    if (!repositoryPattern.match(source.repository).hasMatch()) {
        source.repository.clear();
    }
    source.catalog = o.value(QLatin1String("catalog")).toString();
    source.sha256 = o.value(QLatin1String("sha256")).toString();
    if (!sumPattern.match(source.sha256).hasMatch()) {
        source.sha256.clear();
    }
    source.closedSource = o.value(QLatin1String("closed_source")).toBool();
    return source;
}

bool writeSource(const QString& directory, const PluginSource& source) {
    QSaveFile file(directory + QStringLiteral("/source.json"));
    QJsonObject o;
    if (!source.repository.isEmpty()) {
        o.insert(QStringLiteral("repository"), source.repository);
    }
    if (!source.catalog.isEmpty()) {
        o.insert(QStringLiteral("catalog"), source.catalog);
    }
    if (!source.sha256.isEmpty()) {
        o.insert(QStringLiteral("sha256"), source.sha256);
    }
    if (source.closedSource) {
        o.insert(QStringLiteral("closed_source"), true);
    }
    return file.open(QIODevice::WriteOnly) && file.write(QJsonDocument(o).toJson()) > 0 && file.commit();
}

QString PluginManager::userDirectory() {
    return QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + QStringLiteral("/") +
           QStringLiteral(ZEN_PLUGIN_TECHNICAL_NAME) + QStringLiteral("/plugins");
}

QStringList defaultPluginDirectories() {
    const QString overridden = qEnvironmentVariable("ZEN_PLUGIN_PATH");
    if (!overridden.isEmpty()) {
        return overridden.split(u':', Qt::SkipEmptyParts);
    }
    return {PluginManager::userDirectory(), QStringLiteral(ZEN_PLUGIN_SYSTEM_DIR)};
}

PluginManager::PluginManager(Options options) : m_options(std::move(options)) {}

PluginManager::~PluginManager() {
    shutdown();
    if (g_manager == this) {
        g_manager = nullptr;
    }
}

bool PluginManager::isEnabled(const QString& id) { return !settingsList(kSettingsDisabled).contains(id); }

void PluginManager::setEnabled(const QString& id, bool enabled) {
    QStringList disabled = settingsList(kSettingsDisabled);
    disabled.removeAll(id);
    if (!enabled) {
        disabled << id;
    } else {
        QStringList crashedIds = settingsList(kSettingsCrashed);
        crashedIds.removeAll(id);
        setSettingsList(kSettingsCrashed, crashedIds);
    }
    setSettingsList(kSettingsDisabled, disabled);
}

std::vector<BlockedPlugin> PluginManager::blockedPlugins() {
    std::vector<BlockedPlugin> blocked;
    const QJsonArray list = QJsonDocument::fromJson(QSettings().value(QLatin1String(kSettingsBlocked)).toByteArray()).array();
    for (const QJsonValue& value : list) {
        const QJsonObject o = value.toObject();
        BlockedPlugin b;
        b.id = o.value(QLatin1String("id")).toString();
        b.version = o.value(QLatin1String("version")).toString();
        b.sha256 = o.value(QLatin1String("sha256")).toString().toLower();
        b.reason = o.value(QLatin1String("reason")).toString();
        b.catalog = o.value(QLatin1String("catalog")).toString();
        if (!b.id.isEmpty() || !b.sha256.isEmpty()) {
            blocked.push_back(b);
        }
    }
    return blocked;
}

void PluginManager::setBlockedPlugins(const std::vector<BlockedPlugin>& blocked) {
    QJsonArray list;
    for (const BlockedPlugin& b : blocked) {
        QJsonObject o;
        o.insert(QStringLiteral("id"), b.id);
        o.insert(QStringLiteral("version"), b.version);
        o.insert(QStringLiteral("sha256"), b.sha256);
        o.insert(QStringLiteral("reason"), b.reason);
        o.insert(QStringLiteral("catalog"), b.catalog);
        list.append(o);
    }
    QSettings().setValue(QLatin1String(kSettingsBlocked), QJsonDocument(list).toJson(QJsonDocument::Compact));
}

std::optional<QString> PluginManager::blockReason(const PluginRecord& record) {
    for (const BlockedPlugin& b : blockedPlugins()) {
        if (!b.catalog.isEmpty() && b.catalog != record.catalog) {
            continue; // another catalog only speaks for its own plugins
        }
        const bool byPackage = !b.sha256.isEmpty() && b.sha256 == record.packageSha256;
        const bool byVersion = !b.id.isEmpty() && b.id == record.id && (b.version.isEmpty() || b.version == record.version);
        if (byPackage || byVersion) {
            const QString general = tx("A catalog withdrew this version of the plugin.");
            return b.reason.isEmpty() ? general : general + u' ' + tx("Reason: %1").arg(b.reason);
        }
    }
    return std::nullopt;
}

bool PluginManager::crashed(const QString& id) { return settingsList(kSettingsCrashed).contains(id); }

void PluginManager::markCrashed(const QString& id) {
    QStringList crashedIds = settingsList(kSettingsCrashed);
    crashedIds << id;
    setSettingsList(kSettingsCrashed, crashedIds);
}

bool PluginManager::takeRemovalNotice(const QString& id, const QString& function) {
    QStringList notified = settingsList(kSettingsNotified);
    const QString key = id + u'/' + function;
    if (notified.contains(key)) {
        return false;
    }
    notified << key;
    setSettingsList(kSettingsNotified, notified);
    return true;
}

QString PluginManager::pluginInStack(const QString& stack, const QStringList& directories) {
    for (const QString& line : stack.split(u'\n')) {
        // backtrace_symbols: "/path/lib.so(symbol+0x12) [0x7f…]" or "/path/lib.so(+0x12) [0x7f…]"
        const QString path = line.section(u'(', 0, 0).section(u' ', 0, 0).trimmed();
        if (!path.startsWith(u'/')) {
            continue;
        }
        for (QString dir : directories) {
            dir = QDir::cleanPath(dir);
            if (!path.startsWith(dir + u'/')) {
                continue;
            }
            const QString rest = path.mid(dir.size() + 1);
            if (rest.contains(u'/')) {
                return rest.section(u'/', 0, 0); // <plugins>/<id>/lib/<arch>/<library>
            }
            return rest.endsWith(QLatin1String(".so")) ? rest.chopped(3) : rest; // single file
        }
    }
    return {};
}

void PluginManager::loadAll() {
    g_manager = this;
    g_developer = m_options.developer;
    zen_internal_set_host(hostTable());
    {
        QSettings settings;
        const QString starting = settings.value(QLatin1String(kSettingsStarting)).toString();
        if (!starting.isEmpty()) {
            settings.remove(QLatin1String(kSettingsStarting));
            markCrashed(starting);
        }
    }
    discover();
    m_loaded.clear();
    for (std::size_t i = 0; i < m_records.size(); ++i) {
        m_loaded.push_back(std::make_unique<Loaded>());
        load(m_records[i], *m_loaded.back());
        if (m_records[i].status != PluginRecord::Status::Active) {
            m_records[i].deprecated.clear(); // what it would need to change matters once it runs
        }
    }
}

void PluginManager::discover() {
    m_records.clear();
    QHash<QString, QString> seen; // id → folder it was found in
    const QString systemDir = QDir::cleanPath(QStringLiteral(ZEN_PLUGIN_SYSTEM_DIR));
    for (const QString& folder : m_options.directories) {
        const QDir dir(folder);
        if (!dir.exists()) {
            continue;
        }
        const bool system = QDir::cleanPath(dir.absolutePath()) == systemDir;
        auto add = [&](PluginRecord record) {
            record.system = system;
            if (seen.contains(record.id)) {
                record.status = PluginRecord::Status::Failed;
                record.error = tx("Another copy of this plugin is already loaded from %1.").arg(seen.value(record.id));
                record.library.clear(); // never load it
            } else {
                seen.insert(record.id, record.directory);
            }
            m_records.push_back(std::move(record));
        };
        for (const QFileInfo& entry : dir.entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name)) {
            const QString manifestPath = entry.absoluteFilePath() + QStringLiteral("/manifest.json");
            if (!QFileInfo::exists(manifestPath)) {
                continue;
            }
            PluginRecord record;
            record.directory = entry.absoluteFilePath();
            record.id = entry.fileName();
            record.name = record.id;
            QFile file(manifestPath);
            QJsonParseError parseError{};
            const QJsonDocument doc = file.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(file.readAll(), &parseError)
                                                                     : QJsonDocument();
            const QJsonObject m = doc.object();
            const QString library = m.value(QLatin1String("library")).toString();
            const QStringList apiVersion = m.value(QLatin1String("api")).toString().split(u'.');
            if (!doc.isObject() || m.value(QLatin1String("id")).toString().isEmpty() || library.isEmpty() ||
                apiVersion.size() != 2) {
                record.status = PluginRecord::Status::Failed;
                record.error = tx("The file manifest.json of the plugin is missing information or is damaged.");
                add(std::move(record));
                continue;
            }
            record.id = m.value(QLatin1String("id")).toString();
            record.name = m.value(QLatin1String("name")).toString(record.id);
            record.version = m.value(QLatin1String("version")).toString();
            record.author = m.value(QLatin1String("author")).toString();
            record.license = m.value(QLatin1String("license")).toString();
            record.homepage = m.value(QLatin1String("homepage")).toString();
            record.description = m.value(QLatin1String("description")).toString();
            const PluginSource source = readSource(record.directory);
            record.repository = source.repository;
            record.catalog = source.catalog;
            record.packageSha256 = source.sha256;
            record.closedSource = source.closedSource;
            record.apiMajor = apiVersion[0].toInt();
            record.apiMinor = apiVersion[1].toInt();
            if (!idPattern().match(record.id).hasMatch() || library.contains(u'/')) {
                record.status = PluginRecord::Status::Failed;
                record.error = tx("The file manifest.json of the plugin is missing information or is damaged.");
                add(std::move(record));
                continue;
            }
            const QString forArch = record.directory + QStringLiteral("/lib/") + hostArchitecture() + u'/' + library;
            const QString plain = record.directory + u'/' + library;
            record.library = QFileInfo::exists(forArch) ? forArch : plain;
            add(std::move(record));
        }
        for (const QFileInfo& entry : dir.entryInfoList({QStringLiteral("*.so")}, QDir::Files, QDir::Name)) {
            PluginRecord record;
            record.directory = dir.absolutePath();
            record.library = entry.absoluteFilePath();
            record.id = entry.completeBaseName();
            record.name = record.id;
            add(std::move(record));
        }
    }
}

bool PluginManager::checkImports(PluginRecord& record) {
    ElfInfo elf;
    QString error;
    if (!readElf(record.library, &elf, &error)) {
        record.status = PluginRecord::Status::Failed;
        record.error = error;
        return false;
    }
    if (elf.architecture != hostArchitecture()) {
        record.status = PluginRecord::Status::Incompatible;
        record.error = tx("The plugin is built for %1 computers; this one is %2.").arg(elf.architecture, hostArchitecture());
        return false;
    }
    for (const std::string& import : elf.imports) {
        if (import.rfind("zen_", 0) != 0) {
            continue;
        }
        const QString name = QString::fromStdString(import);
        if (name.startsWith(QLatin1String("zen_internal_"))) {
            record.status = PluginRecord::Status::Failed;
            record.error = tx("The plugin uses %1, a function inside %2 that plugins must not use.").arg(name, programName());
            return false;
        }
        auto refuseRemoved = [&](const QString& removedIn, const QString& replacement) {
            record.status = PluginRecord::Status::Incompatible;
            record.error = replacement.isEmpty()
                               ? tx("The plugin uses %1, which was removed in plugin API %2. It needs an update by its author.")
                                     .arg(name, removedIn)
                               : tx("The plugin uses %1, which was removed in plugin API %2 (replaced by %3). It needs an update by its author.")
                                     .arg(name, removedIn, replacement);
        };
        bool handled = false;
        for (const auto& removed : m_options.extraRemoved) {
            if (removed.name == name) {
                refuseRemoved(removed.removedIn, removed.replacement);
                return false;
            }
        }
        for (std::size_t i = 0; i < api::kRemovedCount; ++i) {
            if (name == QLatin1String(api::kRemoved[i].name)) {
                refuseRemoved(QString::fromUtf8(api::kRemoved[i].removedIn), QString::fromUtf8(api::kRemoved[i].replacement));
                return false;
            }
        }
        for (const DeprecatedUse& extra : m_options.extraDeprecated) {
            if (extra.name == name) {
                record.deprecated.push_back(extra);
                handled = true;
            }
        }
        bool known = false;
        for (std::size_t i = 0; i < api::kSymbolCount; ++i) {
            const api::ApiSymbol& symbol = api::kSymbols[i];
            if (name != QLatin1String(symbol.name)) {
                continue;
            }
            known = true;
            if (symbol.deprecated && !handled) {
                record.deprecated.push_back({name, QString::fromUtf8(symbol.replacement), QString::fromUtf8(symbol.reason),
                                             QString::fromUtf8(symbol.deprecatedRelease), symbol.releasesLeft, false});
            }
        }
        if (!known && !handled) {
            record.status = PluginRecord::Status::Incompatible;
            record.error = tx("The plugin uses %1, which this version of %2 does not have. It probably needs a newer version of %2.")
                               .arg(name, programName());
            return false;
        }
    }
    return true;
}

void PluginManager::load(PluginRecord& record, Loaded& loaded) {
    if (record.library.isEmpty() && record.status == PluginRecord::Status::Failed) {
        return; // duplicate, or damaged manifest
    }
    if (record.status == PluginRecord::Status::Failed && !record.error.isEmpty()) {
        return;
    }
    if (!m_options.enabled) {
        record.status = PluginRecord::Status::Off;
        record.error = tx("%1 was started without plugins (--no-plugins).").arg(programName());
        return;
    }
    if (const std::optional<QString> reason = blockReason(record)) {
        record.status = PluginRecord::Status::Blocked;
        record.error = *reason;
        return;
    }
    if (crashed(record.id)) {
        record.status = PluginRecord::Status::DisabledAfterCrash;
        record.error = tx("%1 closed unexpectedly while this plugin was running, so it was turned off. Turn it on again to try once more.").arg(programName());
        return;
    }
    if (!isEnabled(record.id)) {
        record.status = PluginRecord::Status::Disabled;
        record.error.clear();
        return;
    }
    if (!QFileInfo::exists(record.library)) {
        record.status = PluginRecord::Status::Failed;
        record.error = tx("The plugin has no library for this computer (%1).").arg(hostArchitecture());
        return;
    }
    if (record.apiMajor != 0 && (record.apiMajor != api::kMajor || record.apiMinor > api::kMinor)) {
        record.status = PluginRecord::Status::Incompatible;
        record.error = apiMismatch(record.apiMajor, record.apiMinor);
        return;
    }
    if (!checkImports(record)) {
        return;
    }

    loaded.handle = ::dlopen(QFile::encodeName(record.library).constData(), RTLD_NOW | RTLD_LOCAL);
    if (!loaded.handle) {
        record.status = PluginRecord::Status::Failed;
        record.error = tx("The plugin library could not be loaded: %1").arg(QString::fromLocal8Bit(::dlerror()));
        return;
    }
    loaded.canonicalLibrary = QFileInfo(record.library).canonicalFilePath();
    for (std::size_t i = 0; i < api::kRequiredPluginFunctionCount; ++i) {
        if (!::dlsym(loaded.handle, api::kRequiredPluginFunctions[i])) {
            record.status = PluginRecord::Status::Failed;
            record.error = tx("The plugin does not provide the function %1.").arg(QLatin1String(api::kRequiredPluginFunctions[i]));
            return;
        }
    }
    using Query = const zen_plugin_info* (*)();
    using Init = int (*)(zen_plugin*);
    const auto query = reinterpret_cast<Query>(::dlsym(loaded.handle, "zen_plugin_query"));
    const auto init = reinterpret_cast<Init>(::dlsym(loaded.handle, "zen_plugin_init"));
    loaded.shutdown = reinterpret_cast<void (*)(zen_plugin*)>(::dlsym(loaded.handle, "zen_plugin_shutdown"));

    const zen_plugin_info* info = query();
    if (!info || info->size < kInfoSize10 || !info->id || !info->name) {
        record.status = PluginRecord::Status::Failed;
        record.error = tx("The plugin does not describe itself correctly (zen_plugin_query).");
        return;
    }
    const QString id = fromC(info->id);
    record.apiMajor = int(info->api_major);
    record.apiMinor = int(info->api_minor);
    if (record.apiMajor != api::kMajor || record.apiMinor > api::kMinor) {
        record.status = PluginRecord::Status::Incompatible;
        record.error = apiMismatch(record.apiMajor, record.apiMinor);
        return;
    }
    const bool single = !QFileInfo::exists(record.directory + QStringLiteral("/manifest.json"));
    if (!single && id != record.id) {
        record.status = PluginRecord::Status::Failed;
        record.error = tx("The plugin calls itself %1, but its manifest.json says %2.").arg(id, record.id);
        return;
    }
    // The library knows its own details best; the manifest fills gaps.
    auto take = [](QString& field, const char* value) {
        if (value && *value) {
            field = QString::fromUtf8(value);
        }
    };
    take(record.name, info->name);
    take(record.version, info->version);
    take(record.author, info->author);
    take(record.license, info->license);
    take(record.homepage, info->homepage);
    take(record.description, info->description);

    loaded.plugin = std::make_unique<zen_plugin>();
    loaded.plugin->id = record.id.toUtf8();
    loaded.plugin->directory = QDir::cleanPath(record.directory).toUtf8();
    {
        QSettings settings;
        settings.setValue(QLatin1String(kSettingsStarting), record.id);
        settings.sync();
    }
    Contributions pending;
    loaded.plugin->pending = &pending;
    const int result = init(loaded.plugin.get());
    loaded.plugin->pending = nullptr;
    {
        QSettings settings;
        settings.remove(QLatin1String(kSettingsStarting));
        settings.sync();
    }
    if (result != 0) {
        record.status = PluginRecord::Status::Failed;
        record.error = tx("The plugin could not start (error %1).").arg(result);
        loaded.shutdown = nullptr;
        return;
    }
    record.status = PluginRecord::Status::Active;
    record.error.clear();
    record.contributions = pending.summary();
    m_contributions.append(std::move(pending));
    loaded.plugin->contributions = &m_contributions;
    qInfo().noquote() << "plugin" << record.id << record.version << QStringLiteral("loaded from") << record.library;
}

void PluginManager::shutdown() {
    if (m_shutDown) {
        return;
    }
    m_shutDown = true;
    for (std::size_t i = 0; i < m_loaded.size() && i < m_records.size(); ++i) {
        Loaded& loaded = *m_loaded[i];
        if (m_records[i].status == PluginRecord::Status::Active && loaded.shutdown) {
            loaded.shutdown(loaded.plugin.get());
        }
    }
}

int PluginManager::activeCount() const {
    int count = 0;
    for (const PluginRecord& record : m_records) {
        count += record.status == PluginRecord::Status::Active ? 1 : 0;
    }
    return count;
}

QStringList PluginManager::activeSummary() const {
    QStringList list;
    for (const PluginRecord& record : m_records) {
        if (record.status == PluginRecord::Status::Active) {
            list << (record.version.isEmpty() ? record.id : record.id + u' ' + record.version);
        }
    }
    return list;
}

QString PluginManager::pluginAt(const void* address) const {
    Dl_info info{};
    if (!address || ::dladdr(address, &info) == 0 || !info.dli_fname) {
        return {};
    }
    const QString file = QFileInfo(QFile::decodeName(info.dli_fname)).canonicalFilePath();
    for (std::size_t i = 0; i < m_loaded.size() && i < m_records.size(); ++i) {
        if (!m_loaded[i]->canonicalLibrary.isEmpty() && m_loaded[i]->canonicalLibrary == file) {
            return m_records[i].id;
        }
    }
    return {};
}

void PluginManager::deprecatedCalled(const char* name, const void* caller) {
    const QString id = pluginAt(caller);
    const QString function = QString::fromUtf8(name);
    for (std::size_t i = 0; i < m_records.size() && i < m_loaded.size(); ++i) {
        if (m_records[i].id != id) {
            continue;
        }
        PluginRecord& record = m_records[i];
        Loaded& loaded = *m_loaded[i];
        const bool first = !loaded.warnedDeprecated.contains(function);
        loaded.warnedDeprecated.insert(function);
        if (first || m_options.developer) {
            qWarning().noquote() << "plugin" << id << QStringLiteral("called the deprecated function") << function;
        }
        const bool listed = std::any_of(record.deprecated.begin(), record.deprecated.end(),
                                        [&](const DeprecatedUse& use) { return use.name == function; });
        if (!listed) {
            DeprecatedUse use{function, {}, {}, {}, 0, true};
            for (std::size_t s = 0; s < api::kSymbolCount; ++s) {
                if (function == QLatin1String(api::kSymbols[s].name)) {
                    use = {function, QString::fromUtf8(api::kSymbols[s].replacement), QString::fromUtf8(api::kSymbols[s].reason),
                           QString::fromUtf8(api::kSymbols[s].deprecatedRelease), api::kSymbols[s].releasesLeft, true};
                }
            }
            record.deprecated.push_back(use);
        }
        return;
    }
    if (id.isEmpty()) {
        qWarning().noquote() << QStringLiteral("a plugin called the deprecated function") << function;
    }
}

} // namespace zen::plugins
