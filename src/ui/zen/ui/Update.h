// SPDX-License-Identifier: GPL-3.0-or-later
// Updates (roadmap "Stay up to date"): finding a newer build in the chosen channel and, for the
// AppImage, replacing it. DEVIATION: the original updates itself through its own installer and
// offers beta versions as a setting; here the channels are Release and Nightly.
//
// Every build publishes update.json in its release, signed with Ed25519 (update.json.sig, see
// tools/scripts/update_manifest.py). The program accepts a manifest only with a valid signature of
// one of the keys built into it, and a download only with the size and SHA-256 checksum from the
// manifest. The check runs only after the user agreed to it once.
#pragma once

#include <QByteArray>
#include <QDateTime>
#include <QList>
#include <QObject>
#include <QString>
#include <QUrl>

#include <map>
#include <memory>
#include <optional>

class QCryptographicHash;
class QNetworkAccessManager;
class QNetworkReply;
class QSaveFile;

namespace zen::ui {

enum class UpdateChannel { Release, Nightly };
/// "release" / "nightly" (manifests, settings)
[[nodiscard]] QString channelId(UpdateChannel channel);
[[nodiscard]] std::optional<UpdateChannel> channelFromId(const QString& id);
/// Channel of this build: Nightly for nightly builds, Release otherwise.
[[nodiscard]] UpdateChannel buildChannel();

/// How this copy came to the computer, which decides how it gets updated.
enum class InstallKind {
    AppImage, ///< replaces its own file
    Package,  ///< .deb, .rpm, AUR: updated by the package manager, the program only tells about it
    Portable, ///< portable file: the user downloads the new version from the release page
    OwnBuild, ///< built from source (version suffix other than -nightly or none): no update check
};
[[nodiscard]] InstallKind installKind();

/// Position of a version on main: the count of commits up to it. YEAR.MONTH.NUMBER → NUMBER;
/// <release>+nightly.<n>.<commit> → NUMBER of the release + n ("0" before the first release);
/// suffixes like -dev are ignored. nullopt = not a version number.
[[nodiscard]] std::optional<qint64> versionOrder(const QString& version);

struct UpdateFile {
    QString name;
    QUrl url;
    qint64 size = 0;
    QByteArray sha256; ///< hex, lower case
};

/// Contents of an update manifest (update.json).
struct UpdateInfo {
    UpdateChannel channel = UpdateChannel::Release;
    QString version;
    QString commit;
    QDateTime published;
    QUrl page; ///< release page (changes, all downloads)
    std::map<QString, UpdateFile> files; ///< "appimage-x86_64", "appimage-aarch64"

    /// The AppImage for the architecture of this computer, nullptr if there is none.
    [[nodiscard]] const UpdateFile* appImage() const;
    /// Whether this is a newer build than `currentVersion`.
    [[nodiscard]] bool isNewerThan(const QString& currentVersion) const;
};

/// Starts the AppImage `path` as a new process, without the environment that the running AppImage
/// set up for itself (its mount point goes away when this program exits).
bool startAppImage(const QString& path);

/// Raw Ed25519 public keys (32 bytes each) built into the program.
[[nodiscard]] QList<QByteArray> updateKeys();
/// Whether `signature` (raw Ed25519, 64 bytes) of `data` was made with one of `keys`.
[[nodiscard]] bool verifySignature(const QByteArray& data, const QByteArray& signature, const QList<QByteArray>& keys);
/// Reads a manifest whose signature was already checked. nullopt and `error` if it is invalid.
[[nodiscard]] std::optional<UpdateInfo> parseManifest(const QByteArray& json, QString* error = nullptr);

/// Looks for updates and installs them (network: GitHub releases of the channel).
class Updater : public QObject {
    Q_OBJECT

public:
    enum class State {
        Idle,
        Checking,
        UpToDate,
        Available,
        Downloading,
        Installed, ///< the AppImage was replaced; the new version runs after a restart
        Failed,
    };

    explicit Updater(QObject* parent = nullptr);
    ~Updater() override;

    /// Looks for a newer build in `channel`. `keys` empty = the built-in keys.
    void check(UpdateChannel channel, const QList<QByteArray>& keys = {});
    /// Downloads the AppImage of available() and replaces the file `target` with it.
    void install(const QString& target);
    void cancel();

    [[nodiscard]] State state() const { return m_state; }
    [[nodiscard]] bool busy() const { return m_state == State::Checking || m_state == State::Downloading; }
    /// The newer build found by the last check.
    [[nodiscard]] const std::optional<UpdateInfo>& available() const { return m_available; }
    /// Message of the last error (translated), empty without error.
    [[nodiscard]] QString error() const { return m_error; }
    /// Time of the last successful check (also from earlier sessions).
    [[nodiscard]] static QDateTime lastCheck();
    /// Whether the daily automatic check is due.
    [[nodiscard]] static bool checkDue();
    /// Folder of update.json for `channel`. The environment variable ZEN_UPDATE_URL replaces it.
    [[nodiscard]] static QUrl manifestFolder(UpdateChannel channel);
    /// Version of the running program (build::kVersion; ZEN_UPDATE_CURRENT_VERSION replaces it for tests).
    [[nodiscard]] static QString currentVersion();

    /// Most a manifest or its signature may be (bytes).
    static constexpr qint64 kMaxManifestSize = 256 * 1024;

signals:
    void stateChanged(zen::ui::Updater::State state);
    void downloadProgress(qint64 received, qint64 total);

private:
    QNetworkReply* get(const QUrl& url, qint64 maxSize);
    void manifestFinished();
    void setState(State state, const QString& error = {});
    void downloadFinished();

    QNetworkAccessManager* m_network;
    State m_state = State::Idle;
    QString m_error;
    std::optional<UpdateInfo> m_available;
    UpdateChannel m_channel = UpdateChannel::Release;
    QList<QByteArray> m_keys;
    QNetworkReply* m_manifestReply = nullptr;
    QNetworkReply* m_signatureReply = nullptr;
    QNetworkReply* m_downloadReply = nullptr;
    std::unique_ptr<QSaveFile> m_target;
    std::unique_ptr<QCryptographicHash> m_hash;
    qint64 m_received = 0;
};

} // namespace zen::ui
