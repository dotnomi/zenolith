// SPDX-License-Identifier: GPL-3.0-or-later
// Plugin loader: finding, checking (imports, API version, architecture), loading, turning off,
// crashes and deprecated API. The test plugins come from tests/plugins/test_plugin.c.
#include <zen/plugins/ElfImports.h>
#include <zen/plugins/PluginManager.h>

#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSettings>
#include <QTemporaryDir>
#include <QtTest>

#include <algorithm>
#include <dlfcn.h>

using zen::plugins::PluginManager;
using zen::plugins::PluginRecord;
using Status = PluginRecord::Status;

namespace {

QString built(const QString& name) { return QStringLiteral(ZEN_TEST_PLUGINS "/") + name + QStringLiteral(".so"); }

/// <root>/<id>/manifest.json + lib/<arch>/plugin.so
QString installFolder(const QString& root, const QString& variant, const QString& id,
                      const QString& api = QStringLiteral("1.0")) {
    const QString dir = root + u'/' + id;
    const QString libDir = dir + QStringLiteral("/lib/") + zen::plugins::hostArchitecture();
    QDir().mkpath(libDir);
    QFile::remove(libDir + QStringLiteral("/plugin.so"));
    QFile::copy(built(variant), libDir + QStringLiteral("/plugin.so"));
    QJsonObject manifest{{QStringLiteral("id"), id},
                         {QStringLiteral("name"), QStringLiteral("Manifest Name")},
                         {QStringLiteral("version"), QStringLiteral("0.9")},
                         {QStringLiteral("api"), api},
                         {QStringLiteral("library"), QStringLiteral("plugin.so")}};
    QFile file(dir + QStringLiteral("/manifest.json"));
    file.open(QIODevice::WriteOnly);
    file.write(QJsonDocument(manifest).toJson());
    return dir;
}

const PluginRecord* find(const PluginManager& manager, const QString& id) {
    const auto& all = manager.plugins();
    const auto it = std::find_if(all.begin(), all.end(), [&](const PluginRecord& r) { return r.id == id; });
    return it == all.end() ? nullptr : &*it;
}

zen::plugins::PluginOptions inFolders(const QStringList& folders) {
    zen::plugins::PluginOptions options;
    options.directories = folders;
    return options;
}

} // namespace

class TestPlugins : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() {
        QVERIFY(m_config.isValid());
        QCoreApplication::setOrganizationName(QStringLiteral("zenolith-test"));
        QCoreApplication::setApplicationName(QStringLiteral("tst_plugins"));
        QSettings::setPath(QSettings::NativeFormat, QSettings::UserScope, m_config.path());
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, m_config.path());
    }

    void init() {
        QSettings().remove(QStringLiteral("plugins"));
        m_root = std::make_unique<QTemporaryDir>();
        QVERIFY(m_root->isValid());
    }

    void elfImports() {
        zen::plugins::ElfInfo info;
        QString error;
        QVERIFY2(zen::plugins::readElf(built(QStringLiteral("good")), &info, &error), qPrintable(error));
        QCOMPARE(info.architecture, zen::plugins::hostArchitecture());
        for (const char* name : {"zen_log", "zen_api_version", "zen_host_version", "zen_plugin_directory"}) {
            QVERIFY2(std::find(info.imports.begin(), info.imports.end(), name) != info.imports.end(), name);
        }
        // The plugin's own functions are defined, not imported.
        QVERIFY(std::find(info.imports.begin(), info.imports.end(), "zen_plugin_init") == info.imports.end());

        QFile text(m_root->filePath(QStringLiteral("text.so")));
        QVERIFY(text.open(QIODevice::WriteOnly));
        text.write("not a library");
        text.close();
        QVERIFY(!zen::plugins::readElf(text.fileName(), &info, &error));
        QVERIFY(!error.isEmpty());
    }

    void loadsFolderPlugin() {
        const QString dir = installFolder(m_root->path(), QStringLiteral("good"), QStringLiteral("org.zenolith.test.good"));
        {
            PluginManager manager(inFolders({m_root->path()}));
            QTest::ignoreMessage(QtInfoMsg, QRegularExpression(QStringLiteral("hello from the test plugin")));
            manager.loadAll();
            const PluginRecord* r = find(manager, QStringLiteral("org.zenolith.test.good"));
            QVERIFY(r);
            QCOMPARE(r->status, Status::Active);
            QVERIFY2(r->error.isEmpty(), qPrintable(r->error));
            // The library describes itself; it wins over the manifest.
            QCOMPARE(r->name, QStringLiteral("Test Plugin"));
            QCOMPARE(r->version, QStringLiteral("1.2.3"));
            QCOMPARE(r->license, QStringLiteral("GPL-3.0-or-later"));
            QCOMPARE(manager.activeCount(), 1);
            QCOMPARE(manager.activeSummary(), QStringList{QStringLiteral("org.zenolith.test.good 1.2.3")});
            QVERIFY(r->deprecated.empty());
            QFile started(dir + QStringLiteral("/started"));
            QVERIFY(started.open(QIODevice::ReadOnly));
            QVERIFY(started.readAll().startsWith("1.0 ")); // zen_api_version, zen_plugin_directory work
            QVERIFY(!QFile::exists(dir + QStringLiteral("/stopped")));
        }
        QVERIFY(QFile::exists(dir + QStringLiteral("/stopped"))); // zen_plugin_shutdown at the end
    }

    void loadsSingleFile() {
        QVERIFY(QFile::copy(built(QStringLiteral("good")), m_root->filePath(QStringLiteral("mytool.so"))));
        PluginManager manager(inFolders({m_root->path()}));
        QTest::ignoreMessage(QtInfoMsg, QRegularExpression(QStringLiteral("hello")));
        manager.loadAll();
        const PluginRecord* r = find(manager, QStringLiteral("mytool"));
        QVERIFY(r);
        QCOMPARE(r->status, Status::Active);
        QCOMPARE(r->name, QStringLiteral("Test Plugin"));
    }

    void turnedOff() {
        const QString dir = installFolder(m_root->path(), QStringLiteral("good"), QStringLiteral("org.zenolith.test.good"));
        PluginManager::setEnabled(QStringLiteral("org.zenolith.test.good"), false);
        PluginManager manager(inFolders({m_root->path()}));
        manager.loadAll();
        const PluginRecord* r = find(manager, QStringLiteral("org.zenolith.test.good"));
        QVERIFY(r);
        QCOMPARE(r->status, Status::Disabled);
        QCOMPARE(r->name, QStringLiteral("Manifest Name")); // not loaded: details from the manifest
        QVERIFY(!QFile::exists(dir + QStringLiteral("/started")));
        PluginManager::setEnabled(QStringLiteral("org.zenolith.test.good"), true);
        QVERIFY(PluginManager::isEnabled(QStringLiteral("org.zenolith.test.good")));
    }

    void noPlugins() {
        installFolder(m_root->path(), QStringLiteral("good"), QStringLiteral("org.zenolith.test.good"));
        PluginManager::Options options = inFolders({m_root->path()});
        options.enabled = false;
        PluginManager manager(options);
        manager.loadAll();
        QCOMPARE(find(manager, QStringLiteral("org.zenolith.test.good"))->status, Status::Off);
        QCOMPARE(manager.activeCount(), 0);
    }

    void refused_data() {
        QTest::addColumn<QString>("variant");
        QTest::addColumn<QString>("api");
        QTest::addColumn<int>("status");
        QTest::addColumn<QString>("message");
        QTest::newRow("init fails") << "failing" << "1.0" << int(Status::Failed) << "error 7";
        QTest::newRow("no query") << "no_query" << "1.0" << int(Status::Failed) << "zen_plugin_query";
        QTest::newRow("newer API in library") << "newer" << "1.0" << int(Status::Incompatible) << "needs a newer version";
        QTest::newRow("newer API in manifest") << "good" << "1.99" << int(Status::Incompatible) << "needs a newer version";
        QTest::newRow("other major API") << "good" << "2.0" << int(Status::Incompatible) << "plugin API 2.0";
        QTest::newRow("internal function") << "internal" << "1.0" << int(Status::Failed) << "zen_internal_set_host";
        QTest::newRow("unknown function") << "unknown" << "1.0" << int(Status::Incompatible) << "zen_function_from_the_future";
    }

    void refused() {
        QFETCH(QString, variant);
        QFETCH(QString, api);
        QFETCH(int, status);
        QFETCH(QString, message);
        const QString dir = installFolder(m_root->path(), variant, QStringLiteral("org.zenolith.test.good"), api);
        PluginManager manager(inFolders({m_root->path()}));
        manager.loadAll();
        const PluginRecord* r = find(manager, QStringLiteral("org.zenolith.test.good"));
        QVERIFY(r);
        QCOMPARE(int(r->status), status);
        QVERIFY2(r->error.contains(message), qPrintable(r->error));
        QCOMPARE(manager.activeCount(), 0);
    }

    void manifestMustMatch() {
        installFolder(m_root->path(), QStringLiteral("good"), QStringLiteral("org.zenolith.test.other"));
        PluginManager manager(inFolders({m_root->path()}));
        manager.loadAll();
        const PluginRecord* r = find(manager, QStringLiteral("org.zenolith.test.other"));
        QVERIFY(r);
        QCOMPARE(r->status, Status::Failed);
        QVERIFY2(r->error.contains(QStringLiteral("org.zenolith.test.good")), qPrintable(r->error));
    }

    void damagedManifest() {
        QDir().mkpath(m_root->filePath(QStringLiteral("broken")));
        QFile file(m_root->filePath(QStringLiteral("broken/manifest.json")));
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("{ not json");
        file.close();
        PluginManager manager(inFolders({m_root->path()}));
        manager.loadAll();
        const PluginRecord* r = find(manager, QStringLiteral("broken"));
        QVERIFY(r);
        QCOMPARE(r->status, Status::Failed);
        QVERIFY(r->error.contains(QStringLiteral("manifest.json")));
    }

    void firstFolderWins() {
        QTemporaryDir second;
        installFolder(m_root->path(), QStringLiteral("good"), QStringLiteral("org.zenolith.test.good"));
        installFolder(second.path(), QStringLiteral("good"), QStringLiteral("org.zenolith.test.good"));
        PluginManager manager(inFolders({m_root->path(), second.path()}));
        QTest::ignoreMessage(QtInfoMsg, QRegularExpression(QStringLiteral("hello")));
        manager.loadAll();
        QCOMPARE(manager.plugins().size(), std::size_t(2));
        QCOMPARE(manager.plugins()[0].status, Status::Active);
        QCOMPARE(manager.plugins()[1].status, Status::Failed);
        QVERIFY(manager.plugins()[1].error.contains(QStringLiteral("Another copy")));
    }

    void deprecatedFromFile() {
        installFolder(m_root->path(), QStringLiteral("good"), QStringLiteral("org.zenolith.test.good"));
        PluginManager::Options options = inFolders({m_root->path()});
        options.extraDeprecated.push_back({QStringLiteral("zen_log"), QStringLiteral("zen_log2"),
                                           QStringLiteral("Old."), QStringLiteral("2027.3.412"), 2, false});
        PluginManager manager(options);
        QTest::ignoreMessage(QtInfoMsg, QRegularExpression(QStringLiteral("hello")));
        manager.loadAll();
        const PluginRecord* r = find(manager, QStringLiteral("org.zenolith.test.good"));
        QCOMPARE(r->status, Status::Active); // deprecated still works
        QCOMPARE(r->deprecated.size(), std::size_t(1));
        QCOMPARE(r->deprecated[0].name, QStringLiteral("zen_log"));
        QCOMPARE(r->deprecated[0].replacement, QStringLiteral("zen_log2"));
        QCOMPARE(r->deprecated[0].releasesLeft, 2);
        QVERIFY(!r->deprecated[0].atRunTime);
    }

    void deprecatedAtRunTime() {
        const QString dir = installFolder(m_root->path(), QStringLiteral("good"), QStringLiteral("org.zenolith.test.good"));
        PluginManager manager(inFolders({m_root->path()}));
        QTest::ignoreMessage(QtInfoMsg, QRegularExpression(QStringLiteral("hello")));
        manager.loadAll();
        // libzenolith-plugin reports a call of a deprecated function with the caller's address.
        void* handle = ::dlopen(QFile::encodeName(dir + QStringLiteral("/lib/") + zen::plugins::hostArchitecture() +
                                                  QStringLiteral("/plugin.so")).constData(),
                                RTLD_NOW | RTLD_NOLOAD);
        QVERIFY(handle);
        const void* inPlugin = ::dlsym(handle, "zen_plugin_init");
        QCOMPARE(manager.pluginAt(inPlugin), QStringLiteral("org.zenolith.test.good"));
        QCOMPARE(manager.pluginAt(reinterpret_cast<const void*>(&find)), QString());
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression(QStringLiteral("deprecated function zen_log")));
        manager.deprecatedCalled("zen_log", inPlugin);
        manager.deprecatedCalled("zen_log", inPlugin); // warned once
        const PluginRecord* r = find(manager, QStringLiteral("org.zenolith.test.good"));
        QCOMPARE(r->deprecated.size(), std::size_t(1));
        QVERIFY(r->deprecated[0].atRunTime);
        ::dlclose(handle);
    }

    void removed() {
        installFolder(m_root->path(), QStringLiteral("good"), QStringLiteral("org.zenolith.test.good"));
        PluginManager::Options options = inFolders({m_root->path()});
        options.extraRemoved.push_back({QStringLiteral("zen_plugin_directory"), QStringLiteral("zen_plugin_path"),
                                        QStringLiteral("2.0")});
        PluginManager manager(options);
        manager.loadAll();
        const PluginRecord* r = find(manager, QStringLiteral("org.zenolith.test.good"));
        QCOMPARE(r->status, Status::Incompatible);
        QVERIFY2(r->error.contains(QStringLiteral("zen_plugin_path")), qPrintable(r->error));
    }

    void crash() {
        const QString root = m_root->path();
        installFolder(root, QStringLiteral("good"), QStringLiteral("org.zenolith.test.good"));
        const QString stack = QStringLiteral("/usr/bin/zenolith(+0x1234) [0x55d1]\n") + root +
                              QStringLiteral("/org.zenolith.test.good/lib/x86_64/plugin.so(zen_plugin_init+0x2a) [0x7f12]\n"
                                             "/lib/x86_64-linux-gnu/libc.so.6(+0x2a1ca) [0x7f13]\n");
        QCOMPARE(PluginManager::pluginInStack(stack, {QStringLiteral("/elsewhere"), root}),
                 QStringLiteral("org.zenolith.test.good"));
        QCOMPARE(PluginManager::pluginInStack(root + QStringLiteral("/mytool.so(+0x10) [0x1]"), {root}),
                 QStringLiteral("mytool"));
        QCOMPARE(PluginManager::pluginInStack(QStringLiteral("/usr/bin/zenolith(+0x1) [0x2]"), {root}), QString());

        PluginManager::markCrashed(QStringLiteral("org.zenolith.test.good"));
        {
            PluginManager manager(inFolders({root}));
            manager.loadAll();
            QCOMPARE(find(manager, QStringLiteral("org.zenolith.test.good"))->status, Status::DisabledAfterCrash);
        }
        PluginManager::setEnabled(QStringLiteral("org.zenolith.test.good"), true); // turning on forgets the crash
        QVERIFY(!PluginManager::crashed(QStringLiteral("org.zenolith.test.good")));
        PluginManager manager(inFolders({root}));
        QTest::ignoreMessage(QtInfoMsg, QRegularExpression(QStringLiteral("hello")));
        manager.loadAll();
        QCOMPARE(find(manager, QStringLiteral("org.zenolith.test.good"))->status, Status::Active);
    }

private:
    QTemporaryDir m_config;
    std::unique_ptr<QTemporaryDir> m_root;
};

QTEST_GUILESS_MAIN(TestPlugins)
#include "tst_plugins.moc"
