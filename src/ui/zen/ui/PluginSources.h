// SPDX-License-Identifier: GPL-3.0-or-later
// Where plugins come from besides a file:
// - catalogs: a catalog.json that lists plugins with every version it approved, each with the
//   address and checksum of its package, and the versions it withdrew ("blocked"). The official
//   catalog (github.com/dotnomi/zenolith-plugin-catalog, reviewed by the maintainers) is set up
//   from the start; users can turn it off and add others. A plugin from a catalog is only updated
//   to versions that catalog lists, so a new release nobody approved never reaches anyone.
// - GitHub repositories with the layout of the SDK's template (sdk/examples/hello), whose newest
//   release carries <id>-<version>.zenplugin and its .sha256. Nobody reviews these.
//
// Network access goes to api.github.com (releases), the package downloads and the catalog URLs
// only, over https. ZEN_PLUGIN_GITHUB_API, ZEN_PLUGIN_RAW_URL and ZEN_PLUGIN_OFFICIAL_CATALOG
// replace the addresses (tests use file:// folders; file:// is accepted only then).
#pragma once

#include <zen/plugins/PluginManager.h>

#include <QByteArray>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QUrl>

#include <functional>
#include <map>
#include <optional>
#include <vector>

class QNetworkAccessManager;
class QNetworkReply;

namespace zen::ui {

/// "owner/name" from "owner/name", "github.com/owner/name", "https://github.com/owner/name(.git)(/…)";
/// empty if it is none of these.
[[nodiscard]] QString parseRepository(const QString& text);

/// -1, 0 or 1 for dotted version numbers ("1.10.0" > "1.9"; a leading "v" is ignored; text after
/// the numbers, as in "1.0.0-beta", sorts before the plain number).
[[nodiscard]] int compareVersions(const QString& a, const QString& b);

/// The newest release of a plugin repository.
struct PluginRelease {
    QString repository; ///< owner/name
    QString version;    ///< the tag without a leading "v"
    QUrl page;          ///< release page
    QString assetName;
    QUrl package;
    QUrl checksum;      ///< the .sha256 next to the package
};

/// One version of a plugin a catalog approved.
struct CatalogVersion {
    QString version;
    int apiMajor = 0;
    int apiMinor = 0;
    QStringList architectures; ///< as in lib/<architecture>/
    QUrl package;
    QByteArray sha256; ///< lower-case hex
};

/// A plugin listed in a catalog.
struct CatalogPlugin {
    QString id;
    QString name;
    QString description;
    QString author;
    QString license;
    QString homepage;
    QString repository; ///< "owner/name" of its source code or releases, may be empty
    bool closedSource = false; ///< its source code is not public: only its packages were reviewed
    std::vector<CatalogVersion> versions;

    /// The newest version that runs here (this computer, this plugin API), or null.
    [[nodiscard]] const CatalogVersion* newestUsable() const;
};

struct Catalog {
    QString source; ///< as the user entered it ("owner/name" or a URL), or the official address
    QUrl url;
    QString name;
    bool official = false;
    std::vector<CatalogPlugin> plugins;
    std::vector<plugins::BlockedPlugin> blocked;
    QString error; ///< why it could not be read (translated), empty if fine
};

/// A plugin version picked from a catalog, to install.
struct CatalogChoice {
    QUrl catalog;
    QString catalogName;
    bool official = false;
    CatalogPlugin plugin;
    CatalogVersion version;
};

/// A newer version of an installed plugin: from the catalog it came from, or from the newest
/// release of its repository.
struct PluginUpdate {
    QString version;
    std::optional<CatalogChoice> fromCatalog;
    std::optional<PluginRelease> fromRepository;
};

/// What the update check found.
struct PluginCheck {
    std::map<QString, PluginUpdate> updates; ///< by plugin ID
    /// Installed plugins (ID, reason) that the catalogs withdrew since they were loaded.
    std::vector<std::pair<QString, QString>> newlyBlocked;
};

class PluginSources : public QObject {
    Q_OBJECT

public:
    explicit PluginSources(QObject* parent = nullptr);

    /// The newest release of `repository` ("owner/name"). `done` gets it, or an error message.
    void latestRelease(const QString& repository,
                       std::function<void(std::optional<PluginRelease>, QString error)> done);
    /// Downloads the package of `release` to `file` and checks it against its .sha256. `done` gets
    /// an error message, or the checksum of the package.
    void download(const PluginRelease& release, const QString& file,
                  std::function<void(QString error, QByteArray sha256)> done);
    /// Downloads `url` to `file` if its SHA-256 is `sha256`.
    void download(const QUrl& url, const QByteArray& sha256, const QString& file,
                  std::function<void(QString error)> done);
    /// Reads all catalogs: the official one (unless turned off) and catalogSources(). Saves the
    /// versions they withdrew (PluginManager::setBlockedPlugins).
    void loadCatalogs(std::function<void(std::vector<Catalog>)> done);
    /// Reads the catalogs and the repositories the installed plugins came from: newer versions,
    /// and plugins that were withdrawn.
    void checkUpdates(const plugins::PluginManager& plugins, std::function<void(PluginCheck)> done);

    /// Address of the official catalog.
    [[nodiscard]] static QUrl officialCatalog();
    /// Whether the official catalog is used (settings "plugins/officialCatalog", default on).
    [[nodiscard]] static bool officialCatalogEnabled();
    static void setOfficialCatalogEnabled(bool enabled);
    /// Catalogs the user added (settings "plugins/catalogs").
    [[nodiscard]] static QStringList catalogSources();
    static void setCatalogSources(const QStringList& sources);
    /// URL of a catalog: a URL as given, "owner/name" → catalog.json at the top of that repository.
    [[nodiscard]] static QUrl catalogUrl(const QString& source);
    /// Reads a catalog.json (for loadCatalogs and tests). Sets `error` if it is none.
    static void parseCatalog(const QByteArray& json, Catalog& catalog);

    /// Most a package may be (bytes), like the limit for installing one.
    static constexpr qint64 kMaxPackage = qint64(256) << 20;

private:
    QNetworkReply* get(const QUrl& url, qint64 maxSize, bool api);
    QNetworkAccessManager* m_network;
};

} // namespace zen::ui
