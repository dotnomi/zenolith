// SPDX-License-Identifier: GPL-3.0-or-later
#include <zen/ui/PluginSources.h>

#include <zen/plugins/ApiData.h>
#include <zen/plugins/ElfImports.h>
#include <zen/plugins/PluginManager.h>
#include <zen/ui/BuildInfo.h>
#include <zen/ui/Translate.h>

#include <QCryptographicHash>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QPointer>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSet>
#include <QSettings>

#include <memory>

namespace zen::ui {

namespace {

constexpr int kTimeoutMs = 30'000;
constexpr qint64 kMaxJson = 4 << 20;
constexpr auto kOfficialCatalogRepository = "dotnomi/zenolith-plugin-catalog";

QUrl apiBase() {
    const QString overridden = qEnvironmentVariable("ZEN_PLUGIN_GITHUB_API");
    return QUrl(overridden.isEmpty() ? QStringLiteral("https://api.github.com") : overridden);
}

/// Where catalogs given as "owner/name" are published (GitHub Pages of that repository).
QUrl pagesUrl(const QString& repository) {
    const QString overridden = qEnvironmentVariable("ZEN_PLUGIN_PAGES_URL");
    const qsizetype slash = repository.indexOf(u'/');
    if (!overridden.isEmpty()) {
        QUrl url(overridden);
        QString path = url.path();
        if (!path.endsWith(u'/')) {
            path += u'/';
        }
        url.setPath(path + repository + QStringLiteral("/catalog.json"));
        return url;
    }
    return QUrl(QStringLiteral("https://%1.github.io/%2/catalog.json")
                    .arg(repository.left(slash).toLower(), repository.mid(slash + 1)));
}

bool isSha256(const QByteArray& hex) {
    static const QRegularExpression pattern(QStringLiteral("^[0-9a-f]{64}$"));
    return pattern.match(QString::fromLatin1(hex)).hasMatch();
}

/// https, or file:// while the GitHub addresses point to local folders (tests).
bool allowed(const QUrl& url) {
    if (!url.isValid()) {
        return false;
    }
    if (url.scheme() == QLatin1String("https")) {
        return true;
    }
    return url.scheme() == QLatin1String("file") && apiBase().scheme() == QLatin1String("file");
}

QUrl join(const QUrl& base, const QString& path) {
    QUrl url = base;
    QString p = url.path();
    if (!p.endsWith(u'/')) {
        p += u'/';
    }
    url.setPath(p + path);
    return url;
}

QString replyError(QNetworkReply* reply) {
    const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    if (status == 404 || reply->error() == QNetworkReply::ContentNotFoundError) {
        return tx("Not found.");
    }
    if (reply->error() == QNetworkReply::OperationCanceledError) {
        return tx("The download was too large or took too long.");
    }
    return reply->errorString();
}

/// Calls `done` with the body of a finished reply, or an error message.
void whenFinished(QNetworkReply* reply, std::function<void(QByteArray, QString)> done) {
    QObject::connect(reply, &QNetworkReply::finished, reply, [reply, done = std::move(done)] {
        reply->deleteLater();
        if (reply->error() != QNetworkReply::NoError) {
            done({}, replyError(reply));
            return;
        }
        done(reply->readAll(), {});
    });
}

} // namespace

QString parseRepository(const QString& text) {
    static const QRegularExpression pattern(QStringLiteral(
        R"(^\s*(?:(?:https?://)?(?:www\.)?github\.com/)?([A-Za-z0-9](?:[A-Za-z0-9-]{0,38}))/([A-Za-z0-9_.-]{1,100}?)(?:\.git)?/?(?:[/?#].*)?\s*$)"));
    const QRegularExpressionMatch m = pattern.match(text);
    if (!m.hasMatch() || m.captured(2) == QLatin1String(".") || m.captured(2) == QLatin1String("..")) {
        return {};
    }
    return m.captured(1) + u'/' + m.captured(2);
}

int compareVersions(const QString& a, const QString& b) {
    static const QRegularExpression numbers(QStringLiteral(R"(^v?(\d+(?:\.\d+)*)(.*)$)"));
    const QRegularExpressionMatch ma = numbers.match(a.trimmed());
    const QRegularExpressionMatch mb = numbers.match(b.trimmed());
    if (!ma.hasMatch() || !mb.hasMatch()) {
        return QString::compare(a, b) < 0 ? -1 : (a == b ? 0 : 1);
    }
    const QStringList pa = ma.captured(1).split(u'.');
    const QStringList pb = mb.captured(1).split(u'.');
    for (qsizetype i = 0; i < std::max(pa.size(), pb.size()); ++i) {
        const qlonglong x = i < pa.size() ? pa[i].toLongLong() : 0;
        const qlonglong y = i < pb.size() ? pb[i].toLongLong() : 0;
        if (x != y) {
            return x < y ? -1 : 1;
        }
    }
    const QString sa = ma.captured(2);
    const QString sb = mb.captured(2);
    if (sa == sb) {
        return 0;
    }
    if (sa.isEmpty() || sb.isEmpty()) {
        return sa.isEmpty() ? 1 : -1; // 1.0.0 > 1.0.0-beta
    }
    return sa < sb ? -1 : 1;
}

PluginSources::PluginSources(QObject* parent) : QObject(parent), m_network(new QNetworkAccessManager(this)) {}

QNetworkReply* PluginSources::get(const QUrl& url, qint64 maxSize, bool api) {
    QNetworkRequest request(url);
    request.setHeader(QNetworkRequest::UserAgentHeader,
                      QStringLiteral("%1/%2").arg(QString::fromUtf8(build::kProjectName), QString::fromUtf8(build::kVersion)));
    if (api) {
        request.setRawHeader(QByteArrayLiteral("Accept"), QByteArrayLiteral("application/vnd.github+json"));
    }
    request.setTransferTimeout(kTimeoutMs);
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    QNetworkReply* reply = m_network->get(request);
    connect(reply, &QNetworkReply::downloadProgress, reply, [reply, maxSize](qint64 received, qint64 total) {
        if (received > maxSize || total > maxSize) {
            reply->abort();
        }
    });
    return reply;
}

void PluginSources::latestRelease(const QString& repository,
                                  std::function<void(std::optional<PluginRelease>, QString)> done) {
    const QString repo = parseRepository(repository);
    const QUrl url = join(apiBase(), QStringLiteral("repos/%1/releases/latest").arg(repo));
    if (repo.isEmpty() || !allowed(url)) {
        done(std::nullopt, tx("“%1” is not a GitHub repository. Enter it as owner/name.").arg(repository));
        return;
    }
    whenFinished(get(url, kMaxJson, true), [repo, done = std::move(done)](const QByteArray& body, const QString& error) {
        if (!error.isEmpty()) {
            done(std::nullopt, tx("The repository %1 has no release: %2").arg(repo, error));
            return;
        }
        const QJsonObject o = QJsonDocument::fromJson(body).object();
        PluginRelease release;
        release.repository = repo;
        release.version = o.value(QLatin1String("tag_name")).toString();
        if (release.version.startsWith(u'v')) {
            release.version.remove(0, 1);
        }
        release.page = QUrl(o.value(QLatin1String("html_url")).toString());
        int packages = 0;
        std::map<QString, QUrl> assets;
        for (const QJsonValue& value : o.value(QLatin1String("assets")).toArray()) {
            const QJsonObject asset = value.toObject();
            assets[asset.value(QLatin1String("name")).toString()] =
                QUrl(asset.value(QLatin1String("browser_download_url")).toString());
        }
        for (const auto& [name, assetUrl] : assets) {
            if (name.endsWith(QLatin1String(".zenplugin"))) {
                ++packages;
                release.assetName = name;
                release.package = assetUrl;
            }
        }
        const auto checksum = assets.find(release.assetName + QStringLiteral(".sha256"));
        if (packages != 1 || checksum == assets.end() || !allowed(release.package) || !allowed(checksum->second) ||
            release.version.isEmpty()) {
            done(std::nullopt,
                 tx("The newest release of %1 is not a plugin release: it needs exactly one .zenplugin file and its .sha256 file.")
                     .arg(repo));
            return;
        }
        release.checksum = checksum->second;
        done(release, {});
    });
}

void PluginSources::download(const PluginRelease& release, const QString& file,
                             std::function<void(QString, QByteArray)> done) {
    auto shared = std::make_shared<std::function<void(QString, QByteArray)>>(std::move(done));
    whenFinished(get(release.checksum, 4096, false), [this, release, file, shared](const QByteArray& sum, const QString& error) {
        const QByteArray expected = sum.trimmed().split(' ').value(0).toLower();
        if (!error.isEmpty() || !isSha256(expected)) {
            (*shared)(tx("The checksum of the plugin could not be downloaded: %1").arg(error.isEmpty() ? tx("It is damaged.") : error),
                      {});
            return;
        }
        download(release.package, expected, file, [shared, expected](const QString& error2) {
            (*shared)(error2, error2.isEmpty() ? expected : QByteArray());
        });
    });
}

void PluginSources::download(const QUrl& url, const QByteArray& sha256, const QString& file,
                             std::function<void(QString)> done) {
    if (!allowed(url) || !isSha256(sha256)) {
        done(tx("The plugin could not be downloaded: %1").arg(tx("Its address or checksum is not valid.")));
        return;
    }
    whenFinished(get(url, kMaxPackage, false), [file, sha256, done = std::move(done)](const QByteArray& data, const QString& error) {
        if (!error.isEmpty()) {
            done(tx("The plugin could not be downloaded: %1").arg(error));
            return;
        }
        if (QCryptographicHash::hash(data, QCryptographicHash::Sha256).toHex() != sha256) {
            done(tx("The downloaded plugin does not match its checksum. It was not installed."));
            return;
        }
        QSaveFile out(file);
        if (!out.open(QIODevice::WriteOnly) || out.write(data) != data.size() || !out.commit()) {
            done(tx("The file could not be saved."));
            return;
        }
        done({});
    });
}

const CatalogVersion* CatalogPlugin::newestUsable() const {
    const CatalogVersion* best = nullptr;
    for (const CatalogVersion& v : versions) {
        const bool runsHere = v.architectures.contains(plugins::hostArchitecture()) && v.apiMajor == plugins::api::kMajor &&
                              v.apiMinor <= plugins::api::kMinor;
        if (runsHere && (!best || compareVersions(v.version, best->version) > 0)) {
            best = &v;
        }
    }
    return best;
}

QUrl PluginSources::officialCatalog() { return catalogUrl(QString::fromLatin1(kOfficialCatalogRepository)); }

bool PluginSources::officialCatalogEnabled() {
    return QSettings().value(QStringLiteral("plugins/officialCatalog"), true).toBool();
}

void PluginSources::setOfficialCatalogEnabled(bool enabled) {
    QSettings().setValue(QStringLiteral("plugins/officialCatalog"), enabled);
}

QStringList PluginSources::catalogSources() {
    return QSettings().value(QStringLiteral("plugins/catalogs")).toStringList();
}

void PluginSources::setCatalogSources(const QStringList& sources) {
    QSettings().setValue(QStringLiteral("plugins/catalogs"), sources);
}

QUrl PluginSources::catalogUrl(const QString& source) {
    const QUrl direct(source.trimmed());
    if (direct.scheme() == QLatin1String("https") || direct.scheme() == QLatin1String("file")) {
        if (!direct.host().endsWith(QLatin1String("github.com")) || direct.path().endsWith(QLatin1String(".json"))) {
            return allowed(direct) ? direct : QUrl();
        }
    }
    const QString repo = parseRepository(source);
    if (repo.isEmpty()) {
        return {};
    }
    const QUrl url = pagesUrl(repo);
    return allowed(url) ? url : QUrl();
}

void PluginSources::parseCatalog(const QByteArray& json, Catalog& c) {
    static const QRegularExpression idPattern(QStringLiteral(R"(^[a-z0-9]+(?:[._-][a-z0-9]+)+$)"));
    const QJsonObject o = QJsonDocument::fromJson(json).object();
    if (o.value(QLatin1String("format")).toInt() != 1) {
        c.error = tx("This is not a plugin catalog, or it needs a newer version.");
        return;
    }
    c.name = o.value(QLatin1String("name")).toString(c.source);
    const QString scope = c.official ? QString() : c.url.toString();
    for (const QJsonValue& value : o.value(QLatin1String("plugins")).toArray()) {
        const QJsonObject p = value.toObject();
        CatalogPlugin plugin;
        plugin.id = p.value(QLatin1String("id")).toString();
        plugin.name = p.value(QLatin1String("name")).toString(plugin.id);
        plugin.description = p.value(QLatin1String("description")).toString();
        plugin.author = p.value(QLatin1String("author")).toString();
        plugin.license = p.value(QLatin1String("license")).toString();
        plugin.homepage = p.value(QLatin1String("homepage")).toString();
        plugin.repository = parseRepository(p.value(QLatin1String("repository")).toString());
        plugin.closedSource = p.value(QLatin1String("source")).toString() == QLatin1String("closed");
        for (const QJsonValue& v : p.value(QLatin1String("versions")).toArray()) {
            const QJsonObject vo = v.toObject();
            CatalogVersion version;
            version.version = vo.value(QLatin1String("version")).toString();
            const QStringList api = vo.value(QLatin1String("api")).toString().split(u'.');
            version.apiMajor = api.value(0).toInt();
            version.apiMinor = api.value(1).toInt();
            for (const QJsonValue& arch : vo.value(QLatin1String("architectures")).toArray()) {
                version.architectures << arch.toString();
            }
            version.package = QUrl(vo.value(QLatin1String("url")).toString());
            version.sha256 = vo.value(QLatin1String("sha256")).toString().toLower().toLatin1();
            if (!version.version.isEmpty() && api.size() == 2 && allowed(version.package) && isSha256(version.sha256)) {
                plugin.versions.push_back(version);
            }
        }
        if (idPattern.match(plugin.id).hasMatch() && !plugin.versions.empty()) {
            c.plugins.push_back(plugin);
        }
    }
    for (const QJsonValue& value : o.value(QLatin1String("blocked")).toArray()) {
        const QJsonObject b = value.toObject();
        plugins::BlockedPlugin blocked;
        blocked.id = b.value(QLatin1String("id")).toString();
        blocked.version = b.value(QLatin1String("version")).toString();
        blocked.sha256 = b.value(QLatin1String("sha256")).toString().toLower();
        blocked.reason = b.value(QLatin1String("reason")).toString();
        blocked.catalog = scope;
        if (!blocked.id.isEmpty() || isSha256(blocked.sha256.toLatin1())) {
            c.blocked.push_back(blocked);
        }
    }
}

namespace {

/// Replaces the saved withdrawn versions of the catalogs that could be read; those of catalogs
/// that could not be read stay, those of catalogs the user removed go.
void saveBlocked(const std::vector<Catalog>& catalogs) {
    std::vector<plugins::BlockedPlugin> kept;
    QSet<QString> known{QString()}; // the official catalog
    QSet<QString> read;
    for (const Catalog& c : catalogs) {
        const QString scope = c.official ? QString() : c.url.toString();
        known.insert(scope);
        if (c.error.isEmpty()) {
            read.insert(scope);
        }
    }
    for (const plugins::BlockedPlugin& b : plugins::PluginManager::blockedPlugins()) {
        if (known.contains(b.catalog) && !read.contains(b.catalog)) {
            kept.push_back(b);
        }
    }
    for (const Catalog& c : catalogs) {
        if (c.error.isEmpty()) {
            kept.insert(kept.end(), c.blocked.begin(), c.blocked.end());
        }
    }
    plugins::PluginManager::setBlockedPlugins(kept);
}

} // namespace

void PluginSources::loadCatalogs(std::function<void(std::vector<Catalog>)> done) {
    std::vector<Catalog> wanted;
    if (officialCatalogEnabled()) {
        Catalog official;
        official.official = true;
        official.url = officialCatalog();
        official.source = official.url.toString();
        official.name = tx("Zenolith Plugins");
        wanted.push_back(official);
    }
    for (const QString& source : catalogSources()) {
        Catalog c;
        c.source = source;
        c.name = source;
        c.url = catalogUrl(source);
        if (c.url == officialCatalog()) {
            continue; // already there
        }
        wanted.push_back(c);
    }
    auto results = std::make_shared<std::vector<Catalog>>(std::move(wanted));
    auto left = std::make_shared<int>(int(results->size()));
    auto shared = std::make_shared<std::function<void(std::vector<Catalog>)>>(std::move(done));
    if (results->empty()) {
        (*shared)({});
        return;
    }
    auto finish = [results, left, shared] {
        if (--*left == 0) {
            saveBlocked(*results);
            (*shared)(std::move(*results));
        }
    };
    for (size_t i = 0; i < results->size(); ++i) {
        Catalog& catalog = (*results)[i];
        if (catalog.url.isEmpty()) {
            catalog.error = tx("This is not a catalog address.");
            finish();
            continue;
        }
        whenFinished(get(catalog.url, kMaxJson, false), [results, i, finish](const QByteArray& body, const QString& error) {
            Catalog& c = (*results)[i];
            if (!error.isEmpty()) {
                c.error = error;
            } else {
                parseCatalog(body, c);
            }
            finish();
        });
    }
}

void PluginSources::checkUpdates(const plugins::PluginManager& manager, std::function<void(PluginCheck)> done) {
    struct Installed {
        QString id, version, repository, catalog;
    };
    auto installed = std::make_shared<std::vector<Installed>>();
    for (const plugins::PluginRecord& record : manager.plugins()) {
        if (!record.id.isEmpty() && !record.directory.isEmpty()) {
            installed->push_back({record.id, record.version, record.repository, record.catalog});
        }
    }
    if (installed->empty()) {
        done({});
        return;
    }
    // Withdrawn versions are judged with the records as they were loaded.
    auto records = std::make_shared<std::vector<plugins::PluginRecord>>(manager.plugins());
    auto shared = std::make_shared<std::function<void(PluginCheck)>>(std::move(done));
    QPointer<PluginSources> self(this);
    loadCatalogs([self, installed, records, shared](const std::vector<Catalog>& catalogs) {
        auto check = std::make_shared<PluginCheck>();
        for (const plugins::PluginRecord& record : *records) {
            if (record.status != plugins::PluginRecord::Status::Blocked) {
                if (const std::optional<QString> reason = plugins::PluginManager::blockReason(record)) {
                    check->newlyBlocked.emplace_back(record.id, *reason);
                }
            }
        }
        std::vector<const Installed*> fromRepositories;
        for (const Installed& plugin : *installed) {
            if (!plugin.catalog.isEmpty()) {
                for (const Catalog& catalog : catalogs) {
                    if (catalog.url.toString() != plugin.catalog || !catalog.error.isEmpty()) {
                        continue;
                    }
                    for (const CatalogPlugin& listed : catalog.plugins) {
                        const CatalogVersion* newest = listed.id == plugin.id ? listed.newestUsable() : nullptr;
                        if (newest && compareVersions(newest->version, plugin.version) > 0) {
                            check->updates[plugin.id] = {newest->version,
                                                         CatalogChoice{catalog.url, catalog.name, catalog.official, listed, *newest},
                                                         std::nullopt};
                        }
                    }
                }
            } else if (!plugin.repository.isEmpty()) {
                fromRepositories.push_back(&plugin);
            }
        }
        if (fromRepositories.empty() || !self) {
            (*shared)(std::move(*check));
            return;
        }
        auto left = std::make_shared<int>(int(fromRepositories.size()));
        for (const Installed* plugin : fromRepositories) {
            self->latestRelease(plugin->repository, [check, left, shared, id = plugin->id, version = plugin->version](
                                                        std::optional<PluginRelease> release, const QString&) {
                if (release && compareVersions(release->version, version) > 0) {
                    check->updates[id] = {release->version, std::nullopt, *release};
                }
                if (--*left == 0) {
                    (*shared)(std::move(*check));
                }
            });
        }
    });
}

} // namespace zen::ui
