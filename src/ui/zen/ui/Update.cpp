// SPDX-License-Identifier: GPL-3.0-or-later
#include <zen/ui/Update.h>

#include <zen/ui/BuildInfo.h>
#include <zen/ui/Translate.h>

#include <QCryptographicHash>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QProcess>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSettings>
#include <QSysInfo>

#include <openssl/evp.h>

namespace zen::ui {

namespace {

const QString kLastCheckKey = QStringLiteral("updates/lastCheck");
/// Largest AppImage that is accepted (sanity limit against a broken manifest).
constexpr qint64 kMaxFileSize = qint64(2) * 1024 * 1024 * 1024;
constexpr int kTimeoutMs = 30'000;

bool allowedUrl(const QUrl& url) {
    return url.isValid() && (url.scheme() == QLatin1String("https") || url.scheme() == QLatin1String("file"));
}

QString architecture() {
    const QString arch = QSysInfo::currentCpuArchitecture();
    if (arch == QLatin1String("arm64")) {
        return QStringLiteral("aarch64");
    }
    return arch; // x86_64
}

} // namespace

// --- Channel, kind, version ----------------------------------------------------------------------

QString channelId(UpdateChannel channel) {
    return channel == UpdateChannel::Nightly ? QStringLiteral("nightly") : QStringLiteral("release");
}

std::optional<UpdateChannel> channelFromId(const QString& id) {
    if (id == QLatin1String("release")) {
        return UpdateChannel::Release;
    }
    if (id == QLatin1String("nightly")) {
        return UpdateChannel::Nightly;
    }
    return std::nullopt;
}

UpdateChannel buildChannel() {
    return qstrcmp(build::kVersionSuffix, "-nightly") == 0 ? UpdateChannel::Nightly : UpdateChannel::Release;
}

InstallKind installKind() {
    const QByteArray suffix(build::kVersionSuffix);
    if (!suffix.isEmpty() && suffix != "-nightly") {
        return InstallKind::OwnBuild;
    }
    if (!qEnvironmentVariableIsEmpty("APPIMAGE")) {
        return InstallKind::AppImage;
    }
    if (!qEnvironmentVariableIsEmpty("ZEN_PORTABLE_FILE")) {
        return InstallKind::Portable;
    }
    return InstallKind::Package;
}

std::optional<qint64> versionOrder(const QString& version) {
    static const QRegularExpression pattern(QStringLiteral(
        R"(^(?:\d{4}\.(?:[1-9]|1[0-2])\.(\d+)|0)(?:\+nightly\.(\d+)\.[0-9a-f]{7,40})?(?:-[A-Za-z0-9.]+)?$)"));
    const QRegularExpressionMatch match = pattern.match(version);
    if (!match.hasMatch()) {
        return std::nullopt;
    }
    const qint64 release = match.captured(1).isEmpty() ? 0 : match.captured(1).toLongLong();
    const qint64 since = match.captured(2).isEmpty() ? 0 : match.captured(2).toLongLong();
    return release + since;
}

bool startAppImage(const QString& path) {
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    const QString mount = env.value(QStringLiteral("APPDIR"));
    if (!mount.isEmpty()) {
        // Paths into the mount point of this AppImage (AppRun, LIBHEIF_PLUGIN_PATH): the new one
        // sets up its own.
        for (const QString& name : env.keys()) {
            QStringList kept;
            const QStringList parts = env.value(name).split(u':');
            for (const QString& part : parts) {
                if (part != mount && !part.startsWith(mount + u'/')) {
                    kept << part;
                }
            }
            if (kept.size() != parts.size()) {
                if (kept.isEmpty() || kept.join(QString()).isEmpty()) {
                    env.remove(name);
                } else {
                    env.insert(name, kept.join(u':'));
                }
            }
        }
    }
    const QString workingDirectory = env.value(QStringLiteral("OWD"));
    for (const char* name : {"APPDIR", "APPIMAGE", "ARGV0", "OWD"}) {
        env.remove(QString::fromLatin1(name));
    }
    QProcess process;
    process.setProgram(path);
    process.setProcessEnvironment(env);
    if (!workingDirectory.isEmpty()) {
        process.setWorkingDirectory(workingDirectory);
    }
    return process.startDetached();
}

// --- Manifest --------------------------------------------------------------------------------------

const UpdateFile* UpdateInfo::appImage() const {
    const auto it = files.find(QStringLiteral("appimage-") + architecture());
    return it == files.end() ? nullptr : &it->second;
}

bool UpdateInfo::isNewerThan(const QString& currentVersion) const {
    const auto mine = versionOrder(currentVersion);
    const auto theirs = versionOrder(version);
    if (!theirs) {
        return false;
    }
    return !mine || *theirs > *mine;
}

QList<QByteArray> updateKeys() {
    QList<QByteArray> keys;
    for (const char* key : build::kUpdateKeys) {
        const QByteArray raw = QByteArray::fromBase64(QByteArray(key));
        if (raw.size() == 32) {
            keys << raw;
        }
    }
    return keys;
}

bool verifySignature(const QByteArray& data, const QByteArray& signature, const QList<QByteArray>& keys) {
    if (signature.size() != 64) {
        return false;
    }
    for (const QByteArray& key : keys) {
        if (key.size() != 32) {
            continue;
        }
        EVP_PKEY* pkey = EVP_PKEY_new_raw_public_key(EVP_PKEY_ED25519, nullptr,
                                                     reinterpret_cast<const unsigned char*>(key.constData()), 32);
        if (!pkey) {
            continue;
        }
        EVP_MD_CTX* ctx = EVP_MD_CTX_new();
        bool valid = false;
        if (ctx && EVP_DigestVerifyInit(ctx, nullptr, nullptr, nullptr, pkey) == 1) {
            valid = EVP_DigestVerify(ctx, reinterpret_cast<const unsigned char*>(signature.constData()),
                                     size_t(signature.size()),
                                     reinterpret_cast<const unsigned char*>(data.constData()), size_t(data.size())) == 1;
        }
        EVP_MD_CTX_free(ctx);
        EVP_PKEY_free(pkey);
        if (valid) {
            return true;
        }
    }
    return false;
}

std::optional<UpdateInfo> parseManifest(const QByteArray& json, QString* error) {
    auto fail = [error](const char* what) -> std::optional<UpdateInfo> {
        if (error) {
            *error = tx(what);
        }
        return std::nullopt;
    };
    QJsonParseError parseError;
    const QJsonDocument doc = QJsonDocument::fromJson(json, &parseError);
    if (!doc.isObject()) {
        return fail("not a JSON object");
    }
    const QJsonObject root = doc.object();
    if (root.value(QStringLiteral("format")).toInt() != 1) {
        return fail("unknown format");
    }
    UpdateInfo info;
    const auto channel = channelFromId(root.value(QStringLiteral("channel")).toString());
    if (!channel) {
        return fail("unknown channel");
    }
    info.channel = *channel;
    info.version = root.value(QStringLiteral("version")).toString();
    if (!versionOrder(info.version)) {
        return fail("invalid version");
    }
    info.commit = root.value(QStringLiteral("commit")).toString();
    static const QRegularExpression commitPattern(QStringLiteral("^[0-9a-f]{40}$"));
    if (!commitPattern.match(info.commit).hasMatch()) {
        return fail("invalid commit");
    }
    info.published = QDateTime::fromString(root.value(QStringLiteral("published")).toString(), Qt::ISODate);
    info.page = QUrl(root.value(QStringLiteral("page")).toString());
    if (!allowedUrl(info.page)) {
        return fail("invalid page");
    }
    static const QRegularExpression keyPattern(QStringLiteral("^appimage-(x86_64|aarch64)$"));
    static const QRegularExpression hashPattern(QStringLiteral("^[0-9a-f]{64}$"));
    const QJsonObject files = root.value(QStringLiteral("files")).toObject();
    for (auto it = files.begin(); it != files.end(); ++it) {
        if (!keyPattern.match(it.key()).hasMatch()) {
            continue; // kinds of files of later versions
        }
        const QJsonObject entry = it.value().toObject();
        UpdateFile file;
        file.name = entry.value(QStringLiteral("name")).toString();
        file.url = QUrl(entry.value(QStringLiteral("url")).toString());
        file.size = qint64(entry.value(QStringLiteral("size")).toDouble());
        file.sha256 = entry.value(QStringLiteral("sha256")).toString().toLatin1();
        if (file.name.isEmpty() || file.name.contains(u'/') || !allowedUrl(file.url) || file.size <= 0 ||
            file.size > kMaxFileSize || !hashPattern.match(QString::fromLatin1(file.sha256)).hasMatch()) {
            return fail("invalid file entry");
        }
        info.files.emplace(it.key(), file);
    }
    return info;
}

// --- Updater -------------------------------------------------------------------------------------

Updater::Updater(QObject* parent) : QObject(parent), m_network(new QNetworkAccessManager(this)) {}

Updater::~Updater() { cancel(); }

QDateTime Updater::lastCheck() { return QSettings().value(kLastCheckKey).toDateTime(); }

bool Updater::checkDue() {
    const QDateTime last = lastCheck();
    const QDateTime now = QDateTime::currentDateTimeUtc();
    // Once a day; a time in the future (clock was changed) does not block the check.
    return !last.isValid() || last > now || last.secsTo(now) >= 20 * 3600;
}

QUrl Updater::manifestFolder(UpdateChannel channel) {
    const QString override = qEnvironmentVariable("ZEN_UPDATE_URL");
    if (!override.isEmpty()) {
        return QUrl(override);
    }
    return QUrl(QString::fromUtf8(channel == UpdateChannel::Nightly ? build::kUpdateUrlNightly : build::kUpdateUrlRelease));
}

QString Updater::currentVersion() {
    const QString override = qEnvironmentVariable("ZEN_UPDATE_CURRENT_VERSION");
    return override.isEmpty() ? QString::fromUtf8(build::kVersion) : override;
}

void Updater::setState(State state, const QString& error) {
    m_state = state;
    m_error = error;
    emit stateChanged(state);
}

QNetworkReply* Updater::get(const QUrl& url, qint64 maxSize) {
    QNetworkRequest request(url);
    request.setHeader(QNetworkRequest::UserAgentHeader,
                      QStringLiteral("%1/%2").arg(QString::fromUtf8(build::kProjectName), QString::fromUtf8(build::kVersion)));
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

void Updater::check(UpdateChannel channel, const QList<QByteArray>& keys) {
    if (busy()) {
        return;
    }
    m_channel = channel;
    m_keys = keys.isEmpty() ? updateKeys() : keys;
    const QUrl folder = manifestFolder(channel);
    if (folder.isEmpty() || !allowedUrl(folder)) {
        setState(State::Failed, tx("No update source is configured for this build."));
        return;
    }
    const QString base = folder.toString().endsWith(u'/') ? folder.toString() : folder.toString() + u'/';
    m_manifestReply = get(QUrl(base + QStringLiteral("update.json")), kMaxManifestSize);
    m_signatureReply = get(QUrl(base + QStringLiteral("update.json.sig")), kMaxManifestSize);
    for (QNetworkReply* reply : {m_manifestReply, m_signatureReply}) {
        connect(reply, &QNetworkReply::finished, this, [this] {
            if (m_manifestReply && m_signatureReply && m_manifestReply->isFinished() && m_signatureReply->isFinished()) {
                manifestFinished();
            }
        });
    }
    setState(State::Checking);
}

void Updater::manifestFinished() {
    std::unique_ptr<QNetworkReply, void (*)(QNetworkReply*)> manifest(std::exchange(m_manifestReply, nullptr),
                                                                      [](QNetworkReply* r) { r->deleteLater(); });
    std::unique_ptr<QNetworkReply, void (*)(QNetworkReply*)> signature(std::exchange(m_signatureReply, nullptr),
                                                                       [](QNetworkReply* r) { r->deleteLater(); });
    const int status = manifest->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    if (status == 404 || manifest->error() == QNetworkReply::ContentNotFoundError) {
        // No build with update information in this channel yet.
        m_available.reset();
        QSettings().setValue(kLastCheckKey, QDateTime::currentDateTimeUtc());
        setState(State::UpToDate);
        return;
    }
    for (QNetworkReply* reply : {manifest.get(), signature.get()}) {
        if (reply->error() == QNetworkReply::OperationCanceledError) {
            setState(State::Failed, tx("The update information is too large or the check was canceled."));
            return;
        }
        if (reply->error() != QNetworkReply::NoError) {
            setState(State::Failed, tx("The update server could not be reached: %1").arg(reply->errorString()));
            return;
        }
    }
    const QByteArray json = manifest->readAll();
    if (!verifySignature(json, signature->readAll(), m_keys)) {
        setState(State::Failed, tx("The update information has no valid signature and was ignored."));
        return;
    }
    QString problem;
    auto info = parseManifest(json, &problem);
    if (!info) {
        setState(State::Failed, tx("The update information could not be read: %1").arg(problem));
        return;
    }
    if (info->channel != m_channel) {
        setState(State::Failed, tx("The update information belongs to a different channel and was ignored."));
        return;
    }
    QSettings().setValue(kLastCheckKey, QDateTime::currentDateTimeUtc());
    if (info->isNewerThan(currentVersion())) {
        m_available = std::move(info);
        setState(State::Available);
    } else {
        m_available.reset();
        setState(State::UpToDate);
    }
}

void Updater::install(const QString& target) {
    const UpdateFile* file = m_available ? m_available->appImage() : nullptr;
    if (busy() || !file) {
        return;
    }
    m_target = std::make_unique<QSaveFile>(target);
    m_target->setDirectWriteFallback(false); // replace in one step, never half-written
    if (!m_target->open(QIODevice::WriteOnly)) {
        const QString reason = m_target->errorString();
        m_target.reset();
        setState(State::Failed, tx("The file “%1” cannot be replaced (%2). Download the new version from the release page instead.")
                                    .arg(target, reason));
        return;
    }
    m_hash = std::make_unique<QCryptographicHash>(QCryptographicHash::Sha256);
    m_received = 0;
    m_downloadReply = get(file->url, file->size);
    m_downloadReply->setReadBufferSize(1 << 20);
    connect(m_downloadReply, &QNetworkReply::readyRead, this, [this] {
        const QByteArray chunk = m_downloadReply->readAll();
        m_received += chunk.size();
        m_hash->addData(chunk);
        if (m_target->write(chunk) != chunk.size()) {
            m_downloadReply->abort();
        }
    });
    connect(m_downloadReply, &QNetworkReply::downloadProgress, this, [this](qint64 received, qint64) {
        emit downloadProgress(received, m_available->appImage()->size);
    });
    connect(m_downloadReply, &QNetworkReply::finished, this, &Updater::downloadFinished);
    setState(State::Downloading);
}

void Updater::downloadFinished() {
    QNetworkReply* reply = std::exchange(m_downloadReply, nullptr);
    reply->deleteLater();
    const UpdateFile* file = m_available->appImage();
    auto discard = [this](const QString& message) {
        m_target->cancelWriting();
        m_target.reset();
        m_hash.reset();
        setState(State::Failed, message);
    };
    if (reply->error() == QNetworkReply::OperationCanceledError && m_target && m_target->error() != QFileDevice::NoError) {
        discard(tx("The new version could not be written: %1").arg(m_target->errorString()));
        return;
    }
    if (reply->error() != QNetworkReply::NoError) {
        discard(tx("The download failed: %1").arg(reply->errorString()));
        return;
    }
    if (m_received != file->size || m_hash->result().toHex() != file->sha256) {
        discard(tx("The download does not match the update information and was discarded."));
        return;
    }
    const QString path = m_target->fileName();
    const QFileDevice::Permissions permissions = QFileInfo(path).permissions() | QFileDevice::ReadOwner |
                                                 QFileDevice::WriteOwner | QFileDevice::ExeOwner;
    if (!m_target->commit()) {
        const QString reason = m_target->errorString();
        m_target.reset();
        m_hash.reset();
        setState(State::Failed, tx("The new version could not be written: %1").arg(reason));
        return;
    }
    m_target.reset();
    m_hash.reset();
    QFile::setPermissions(path, permissions);
    setState(State::Installed);
}

void Updater::cancel() {
    for (QNetworkReply** reply : {&m_manifestReply, &m_signatureReply, &m_downloadReply}) {
        if (QNetworkReply* r = std::exchange(*reply, nullptr)) {
            r->disconnect(this);
            r->abort();
            r->deleteLater();
        }
    }
    if (m_target) {
        m_target->cancelWriting();
        m_target.reset();
    }
    m_hash.reset();
    if (m_state == State::Checking || m_state == State::Downloading) {
        setState(m_available ? State::Available : State::Idle);
    }
}

} // namespace zen::ui
