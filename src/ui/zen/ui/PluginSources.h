// SPDX-License-Identifier: GPL-3.0-or-later
// Where plugins come from besides a file: GitHub repositories with the layout of the SDK's template
// (sdk/examples/hello), whose releases carry <id>-<version>.zenplugin and its .sha256, and
// catalogs: a catalog.json that lists such repositories.
//
// Network access goes to api.github.com (releases), the asset downloads and the catalog URLs only,
// over https. ZEN_PLUGIN_GITHUB_API and ZEN_PLUGIN_RAW_URL replace the GitHub addresses (tests use
// file:// folders; file:// is accepted only then).
#pragma once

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

namespace zen::plugins {
class PluginManager;
}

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

/// A plugin listed in a catalog.
struct CatalogPlugin {
    QString repository;
    QString id;
    QString name;
    QString description;
    QString author;
    QString license;
};

struct Catalog {
    QString source; ///< as the user entered it ("owner/name" or a URL)
    QString name;
    std::vector<CatalogPlugin> plugins;
    QString error; ///< why it could not be read (translated), empty if fine
};

class PluginSources : public QObject {
    Q_OBJECT

public:
    explicit PluginSources(QObject* parent = nullptr);

    /// The newest release of `repository` ("owner/name"). `done` gets it, or an error message.
    void latestRelease(const QString& repository,
                       std::function<void(std::optional<PluginRelease>, QString error)> done);
    /// Downloads the package of `release` to `file` and checks it against its .sha256.
    void download(const PluginRelease& release, const QString& file, std::function<void(QString error)> done);
    /// Reads all catalogs of catalogSources().
    void loadCatalogs(std::function<void(std::vector<Catalog>)> done);
    /// Looks for newer releases of the plugins installed from a repository. `done` gets the newer
    /// ones by plugin ID; plugins whose repository cannot be reached are left out.
    void checkUpdates(const plugins::PluginManager& plugins,
                      std::function<void(std::map<QString, PluginRelease>)> done);

    /// Catalogs the user added (settings "plugins/catalogs").
    [[nodiscard]] static QStringList catalogSources();
    static void setCatalogSources(const QStringList& sources);
    /// URL of a catalog: a URL as given, "owner/name" → catalog.json at the top of that repository.
    [[nodiscard]] static QUrl catalogUrl(const QString& source);

    /// Most a package may be (bytes), like the limit for installing one.
    static constexpr qint64 kMaxPackage = qint64(256) << 20;

private:
    QNetworkReply* get(const QUrl& url, qint64 maxSize, bool api);
    QNetworkAccessManager* m_network;
};

} // namespace zen::ui
