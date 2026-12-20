// SPDX-License-Identifier: GPL-3.0-or-later
// Updates: versions, signature, manifest, check and download (zen/ui/Update.h). The network part
// runs against file:// folders signed with a key made for the test.
#include <zen/ui/Update.h>

#include <QCryptographicHash>
#include <QDir>
#include <QFileInfo>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSettings>
#include <QSysInfo>
#include <QTemporaryDir>
#include <QTest>

#include <openssl/evp.h>

using namespace zen::ui;

namespace {

/// Ed25519 key pair made with OpenSSL.
struct TestKey {
    EVP_PKEY* key = nullptr;
    TestKey() {
        EVP_PKEY_CTX* ctx = EVP_PKEY_CTX_new_id(EVP_PKEY_ED25519, nullptr);
        EVP_PKEY_keygen_init(ctx);
        EVP_PKEY_keygen(ctx, &key);
        EVP_PKEY_CTX_free(ctx);
    }
    ~TestKey() { EVP_PKEY_free(key); }
    TestKey(const TestKey&) = delete;
    TestKey& operator=(const TestKey&) = delete;

    [[nodiscard]] QByteArray publicKey() const {
        QByteArray raw(32, '\0');
        size_t size = 32;
        EVP_PKEY_get_raw_public_key(key, reinterpret_cast<unsigned char*>(raw.data()), &size);
        return raw;
    }
    [[nodiscard]] QByteArray sign(const QByteArray& data) const {
        QByteArray signature(64, '\0');
        size_t size = 64;
        EVP_MD_CTX* ctx = EVP_MD_CTX_new();
        EVP_DigestSignInit(ctx, nullptr, nullptr, nullptr, key);
        EVP_DigestSign(ctx, reinterpret_cast<unsigned char*>(signature.data()), &size,
                       reinterpret_cast<const unsigned char*>(data.constData()), size_t(data.size()));
        EVP_MD_CTX_free(ctx);
        return signature;
    }
};

QString arch() {
    const QString a = QSysInfo::currentCpuArchitecture();
    return a == QLatin1String("arm64") ? QStringLiteral("aarch64") : a;
}

QByteArray manifest(const QString& channel, const QString& version, const QUrl& fileUrl, const QByteArray& content,
                    const QString& kind = QStringLiteral("appimage-") + arch()) {
    QJsonObject file{{QStringLiteral("name"), QStringLiteral("Zenolith-test.AppImage")},
                     {QStringLiteral("url"), fileUrl.toString()},
                     {QStringLiteral("size"), double(content.size())},
                     {QStringLiteral("sha256"),
                      QString::fromLatin1(QCryptographicHash::hash(content, QCryptographicHash::Sha256).toHex())}};
    QJsonObject root{{QStringLiteral("format"), 1},
                     {QStringLiteral("channel"), channel},
                     {QStringLiteral("version"), version},
                     {QStringLiteral("commit"), QString(40, u'a')},
                     {QStringLiteral("published"), QStringLiteral("2026-12-20T12:00:00Z")},
                     {QStringLiteral("page"), QStringLiteral("https://github.com/dotnomi/zenolith/releases/tag/v2026.12.40")},
                     {QStringLiteral("files"), QJsonObject{{kind, file}}}};
    return QJsonDocument(root).toJson();
}

void write(const QString& path, const QByteArray& data) {
    QFile f(path);
    QVERIFY(f.open(QIODevice::WriteOnly));
    f.write(data);
}

Updater::State waitForResult(Updater& updater) {
    (void)QTest::qWaitFor([&] { return !updater.busy(); }, 10'000);
    return updater.state();
}

} // namespace

class TestUpdate : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() {
        // The time of the last check goes to the settings: keep them away from the real ones.
        QVERIFY(m_config.isValid());
        QCoreApplication::setOrganizationName(QStringLiteral("zenolith-test"));
        QCoreApplication::setApplicationName(QStringLiteral("tst_update"));
        QSettings::setPath(QSettings::NativeFormat, QSettings::UserScope, m_config.path());
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, m_config.path());
    }

    void init() {
        qunsetenv("ZEN_UPDATE_URL");
        qunsetenv("ZEN_UPDATE_CURRENT_VERSION");
    }

    void versionOrder_data() {
        QTest::addColumn<QString>("version");
        QTest::addColumn<qint64>("order");
        QTest::newRow("release") << "2026.12.40" << qint64(40);
        QTest::newRow("own build") << "2026.12.41-dev" << qint64(41);
        QTest::newRow("nightly") << "2026.12.40+nightly.3.605c525" << qint64(43);
        QTest::newRow("nightly before the first release") << "0+nightly.12.605c525" << qint64(12);
        QTest::newRow("nightly own build") << "0+nightly.12.605c525-dev" << qint64(12);
        QTest::newRow("invalid") << "1.0" << qint64(-1);
        QTest::newRow("month 13") << "2026.13.4" << qint64(-1);
        QTest::newRow("empty") << "" << qint64(-1);
    }
    void versionOrder() {
        QFETCH(QString, version);
        QFETCH(qint64, order);
        QCOMPARE(zen::ui::versionOrder(version).value_or(-1), order);
    }

    void newerAcrossChannels() {
        UpdateInfo info;
        info.version = QStringLiteral("2026.12.40");
        QVERIFY(info.isNewerThan(QStringLiteral("2026.12.39")));
        QVERIFY(info.isNewerThan(QStringLiteral("2026.12.30+nightly.9.605c525")));
        QVERIFY(!info.isNewerThan(QStringLiteral("2026.12.30+nightly.10.605c525"))); // same commit
        QVERIFY(!info.isNewerThan(QStringLiteral("2026.12.30+nightly.11.605c525")));
        info.version = QStringLiteral("2026.12.40+nightly.1.abcdef0");
        QVERIFY(info.isNewerThan(QStringLiteral("2026.12.40")));
        QVERIFY(!info.isNewerThan(QStringLiteral("2026.12.41-dev")));
    }

    void builtInKeys() {
        // packaging/update-signing-keys.txt: main key and backup key
        QCOMPARE(updateKeys().size(), 2);
    }

    void signature() {
        TestKey key, other;
        const QByteArray data = "{\"format\":1}";
        const QByteArray sig = key.sign(data);
        QVERIFY(verifySignature(data, sig, {key.publicKey()}));
        QVERIFY(verifySignature(data, sig, {other.publicKey(), key.publicKey()})); // any of the keys
        QVERIFY(!verifySignature(data, sig, {other.publicKey()}));
        QVERIFY(!verifySignature(data + ' ', sig, {key.publicKey()}));
        QVERIFY(!verifySignature(data, sig.left(63), {key.publicKey()}));
        QVERIFY(!verifySignature(data, sig, {}));
        QVERIFY(!verifySignature(data, sig, updateKeys())); // test key is not built in
    }

    void parse() {
        const QByteArray content = "appimage";
        QString error;
        auto info = parseManifest(manifest(QStringLiteral("nightly"), QStringLiteral("2026.12.40+nightly.1.abcdef0"),
                                           QUrl(QStringLiteral("https://example.org/a.AppImage")), content),
                                  &error);
        QVERIFY2(info, qPrintable(error));
        QCOMPARE(info->channel, UpdateChannel::Nightly);
        QVERIFY(info->appImage());
        QCOMPARE(info->appImage()->size, qint64(content.size()));
        QVERIFY(info->published.isValid());

        // Unknown kinds of files (later versions) are skipped
        info = parseManifest(manifest(QStringLiteral("release"), QStringLiteral("2026.12.40"),
                                      QUrl(QStringLiteral("https://example.org/a.flatpak")), content,
                                      QStringLiteral("flatpak")));
        QVERIFY(info);
        QVERIFY(!info->appImage());

        // Only https (and file for tests)
        QVERIFY(!parseManifest(manifest(QStringLiteral("release"), QStringLiteral("2026.12.40"),
                                        QUrl(QStringLiteral("http://example.org/a.AppImage")), content)));
        QVERIFY(!parseManifest(manifest(QStringLiteral("beta"), QStringLiteral("2026.12.40"),
                                        QUrl(QStringLiteral("https://example.org/a.AppImage")), content)));
        QVERIFY(!parseManifest(manifest(QStringLiteral("release"), QStringLiteral("latest"),
                                        QUrl(QStringLiteral("https://example.org/a.AppImage")), content)));
        QVERIFY(!parseManifest("not json"));
    }

    void checkAndInstall() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        TestKey key;
        const QByteArray content = QByteArray("#!/bin/sh\necho new version\n").repeated(1000);
        write(dir.filePath(QStringLiteral("new.AppImage")), content);
        const QByteArray json = manifest(QStringLiteral("release"), QStringLiteral("2026.12.40"),
                                         QUrl::fromLocalFile(dir.filePath(QStringLiteral("new.AppImage"))), content);
        write(dir.filePath(QStringLiteral("update.json")), json);
        write(dir.filePath(QStringLiteral("update.json.sig")), key.sign(json));
        qputenv("ZEN_UPDATE_URL", QUrl::fromLocalFile(dir.path()).toString().toUtf8());

        // Newer → available
        qputenv("ZEN_UPDATE_CURRENT_VERSION", "2026.12.39");
        Updater updater;
        updater.check(UpdateChannel::Release, {key.publicKey()});
        QCOMPARE(waitForResult(updater), Updater::State::Available);
        QCOMPARE(updater.available()->version, QStringLiteral("2026.12.40"));
        QVERIFY(Updater::lastCheck().isValid());

        // Install: replaces the file in one step and keeps it executable
        const QString target = dir.filePath(QStringLiteral("Zenolith.AppImage"));
        write(target, "old version");
        QFile::setPermissions(target, QFile::ReadOwner | QFile::WriteOwner);
        updater.install(target);
        QCOMPARE(waitForResult(updater), Updater::State::Installed);
        QFile installed(target);
        QVERIFY(installed.open(QIODevice::ReadOnly));
        QCOMPARE(installed.readAll(), content);
        QVERIFY(QFileInfo(target).isExecutable());

        // Same or newer version installed → up to date
        qputenv("ZEN_UPDATE_CURRENT_VERSION", "2026.12.40");
        updater.check(UpdateChannel::Release, {key.publicKey()});
        QCOMPARE(waitForResult(updater), Updater::State::UpToDate);
        QVERIFY(!updater.available());

        // Different channel than asked for → ignored
        qputenv("ZEN_UPDATE_CURRENT_VERSION", "2026.12.39");
        updater.check(UpdateChannel::Nightly, {key.publicKey()});
        QCOMPARE(waitForResult(updater), Updater::State::Failed);

        // Signed by another key → ignored
        TestKey other;
        updater.check(UpdateChannel::Release, {other.publicKey()});
        QCOMPARE(waitForResult(updater), Updater::State::Failed);
        QVERIFY(!updater.available());
        QVERIFY(!updater.error().isEmpty());
    }

    void downloadMustMatch() {
        QTemporaryDir dir;
        TestKey key;
        const QByteArray content = "the real AppImage";
        write(dir.filePath(QStringLiteral("new.AppImage")), "a different file!");
        const QByteArray json = manifest(QStringLiteral("nightly"), QStringLiteral("2026.12.40+nightly.1.abcdef0"),
                                         QUrl::fromLocalFile(dir.filePath(QStringLiteral("new.AppImage"))), content);
        write(dir.filePath(QStringLiteral("update.json")), json);
        write(dir.filePath(QStringLiteral("update.json.sig")), key.sign(json));
        qputenv("ZEN_UPDATE_URL", QUrl::fromLocalFile(dir.path()).toString().toUtf8());
        qputenv("ZEN_UPDATE_CURRENT_VERSION", "2026.12.40");
        Updater updater;
        updater.check(UpdateChannel::Nightly, {key.publicKey()});
        QCOMPARE(waitForResult(updater), Updater::State::Available);
        const QString target = dir.filePath(QStringLiteral("Zenolith.AppImage"));
        write(target, "old version");
        updater.install(target);
        QCOMPARE(waitForResult(updater), Updater::State::Failed);
        QFile kept(target);
        QVERIFY(kept.open(QIODevice::ReadOnly));
        QCOMPARE(kept.readAll(), QByteArray("old version")); // untouched
        QCOMPARE(QDir(dir.path()).entryList(QDir::Files | QDir::Hidden).size(), 4); // no leftovers
    }

    void noManifestYet() {
        QTemporaryDir dir;
        qputenv("ZEN_UPDATE_URL", QUrl::fromLocalFile(dir.path()).toString().toUtf8());
        Updater updater;
        updater.check(UpdateChannel::Release);
        // No release with update information in the channel yet: nothing to offer, no error
        QCOMPARE(waitForResult(updater), Updater::State::UpToDate);
    }

private:
    QTemporaryDir m_config;
};

QTEST_GUILESS_MAIN(TestUpdate)
#include "tst_update.moc"
