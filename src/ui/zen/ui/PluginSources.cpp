// SPDX-License-Identifier: GPL-3.0-or-later
#include <zen/ui/PluginSources.h>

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
#include <QRegularExpression>
#include <QSaveFile>
#include <QSettings>

#include <memory>

namespace zen::ui {

namespace {

constexpr int kTimeoutMs = 30'000;
constexpr qint64 kMaxJson = 1 << 20;

QUrl apiBase() {
    const QString overridden = qEnvironmentVariable("ZEN_PLUGIN_GITHUB_API");
    return QUrl(overridden.isEmpty() ? QStringLiteral("https://api.github.com") : overridden);
}

QUrl rawBase() {
    const QString overridden = qEnvironmentVariable("ZEN_PLUGIN_RAW_URL");
    return QUrl(overridden.isEmpty() ? QStringLiteral("https://raw.githubusercontent.com") : overridden);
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

void PluginSources::download(const PluginRelease& release, const QString& file, std::function<void(QString)> done) {
    auto shared = std::make_shared<std::function<void(QString)>>(std::move(done));
    whenFinished(get(release.checksum, 4096, false), [this, release, file, shared](const QByteArray& sum, const QString& error) {
        const QByteArray expected = sum.trimmed().split(' ').value(0).toLower();
        if (!error.isEmpty() || expected.size() != 64) {
            (*shared)(tx("The checksum of the plugin could not be downloaded: %1").arg(error.isEmpty() ? tx("It is damaged.") : error));
            return;
        }
        whenFinished(get(release.package, kMaxPackage, false), [file, expected, shared](const QByteArray& data, const QString& error2) {
            if (!error2.isEmpty()) {
                (*shared)(tx("The plugin could not be downloaded: %1").arg(error2));
                return;
            }
            if (QCryptographicHash::hash(data, QCryptographicHash::Sha256).toHex() != expected) {
                (*shared)(tx("The downloaded plugin does not match its checksum. It was not installed."));
                return;
            }
            QSaveFile out(file);
            if (!out.open(QIODevice::WriteOnly) || out.write(data) != data.size() || !out.commit()) {
                (*shared)(tx("The file could not be saved."));
                return;
            }
            (*shared)({});
        });
    });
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
    const QUrl url = join(rawBase(), repo + QStringLiteral("/HEAD/catalog.json"));
    return allowed(url) ? url : QUrl();
}

void PluginSources::loadCatalogs(std::function<void(std::vector<Catalog>)> done) {
    const QStringList sources = catalogSources();
    auto results = std::make_shared<std::vector<Catalog>>(sources.size());
    auto left = std::make_shared<int>(int(sources.size()));
    auto shared = std::make_shared<std::function<void(std::vector<Catalog>)>>(std::move(done));
    if (sources.isEmpty()) {
        (*shared)({});
        return;
    }
    for (qsizetype i = 0; i < sources.size(); ++i) {
        Catalog& catalog = (*results)[size_t(i)];
        catalog.source = sources[i];
        catalog.name = sources[i];
        const QUrl url = catalogUrl(sources[i]);
        auto finish = [results, left, shared] {
            if (--*left == 0) {
                (*shared)(std::move(*results));
            }
        };
        if (url.isEmpty()) {
            catalog.error = tx("This is not a catalog address.");
            finish();
            continue;
        }
        whenFinished(get(url, kMaxJson, false), [results, i, finish](const QByteArray& body, const QString& error) {
            Catalog& c = (*results)[size_t(i)];
            const QJsonObject o = QJsonDocument::fromJson(body).object();
            if (!error.isEmpty()) {
                c.error = error;
            } else if (o.value(QLatin1String("format")).toInt() != 1) {
                c.error = tx("This is not a plugin catalog, or it needs a newer version.");
            } else {
                c.name = o.value(QLatin1String("name")).toString(c.source);
                for (const QJsonValue& value : o.value(QLatin1String("plugins")).toArray()) {
                    const QJsonObject p = value.toObject();
                    CatalogPlugin plugin;
                    plugin.repository = parseRepository(p.value(QLatin1String("repository")).toString());
                    plugin.id = p.value(QLatin1String("id")).toString();
                    plugin.name = p.value(QLatin1String("name")).toString(plugin.id);
                    plugin.description = p.value(QLatin1String("description")).toString();
                    plugin.author = p.value(QLatin1String("author")).toString();
                    plugin.license = p.value(QLatin1String("license")).toString();
                    if (!plugin.repository.isEmpty() && !plugin.name.isEmpty()) {
                        c.plugins.push_back(plugin);
                    }
                }
            }
            finish();
        });
    }
}

void PluginSources::checkUpdates(const plugins::PluginManager& manager,
                                 std::function<void(std::map<QString, PluginRelease>)> done) {
    std::vector<std::pair<QString, QString>> wanted; // id, installed version
    std::vector<QString> repositories;
    for (const plugins::PluginRecord& record : manager.plugins()) {
        if (!record.repository.isEmpty()) {
            wanted.emplace_back(record.id, record.version);
            repositories.push_back(record.repository);
        }
    }
    auto found = std::make_shared<std::map<QString, PluginRelease>>();
    auto left = std::make_shared<int>(int(wanted.size()));
    auto shared = std::make_shared<std::function<void(std::map<QString, PluginRelease>)>>(std::move(done));
    if (wanted.empty()) {
        (*shared)({});
        return;
    }
    for (size_t i = 0; i < wanted.size(); ++i) {
        latestRelease(repositories[i], [found, left, shared, id = wanted[i].first,
                                        installed = wanted[i].second](std::optional<PluginRelease> release, const QString&) {
            if (release && compareVersions(release->version, installed) > 0) {
                found->emplace(id, *release);
            }
            if (--*left == 0) {
                (*shared)(std::move(*found));
            }
        });
    }
}

} // namespace zen::ui
