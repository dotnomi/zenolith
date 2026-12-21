// SPDX-License-Identifier: GPL-3.0-or-later
// Plugin loader: finding, checking (imports, API version, architecture), loading, turning off,
// crashes and deprecated API. The test plugins come from tests/plugins/test_plugin.c.
#include "full_plugin.h"

#include <zen/core/Document.h>
#include <zen/effects/Effect.h>
#include <zen/io/FileTypeRegistry.h>
#include <zen/plugins/ElfImports.h>
#include <zen/plugins/PluginPackage.h>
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

/// The full test plugin installed in a folder and loaded; its state through dlsym.
struct FullPlugin {
    QTemporaryDir dir;
    std::unique_ptr<PluginManager> manager;
    full_plugin_state* state = nullptr;
    const PluginRecord* record = nullptr;
};

std::unique_ptr<FullPlugin> loadFull();

zen::plugins::PluginOptions inFolders(const QStringList& folders) {
    zen::plugins::PluginOptions options;
    options.directories = folders;
    return options;
}

std::unique_ptr<FullPlugin> loadFull() {
    auto full = std::make_unique<FullPlugin>();
    const QString folder = installFolder(full->dir.path(), QStringLiteral("full"), QStringLiteral("org.zenolith.test.full"));
    full->manager = std::make_unique<PluginManager>(inFolders({full->dir.path()}));
    full->manager->loadAll();
    full->record = find(*full->manager, QStringLiteral("org.zenolith.test.full"));
    void* handle = ::dlopen(QFile::encodeName(folder + QStringLiteral("/lib/") + zen::plugins::hostArchitecture() +
                                              QStringLiteral("/plugin.so")).constData(),
                            RTLD_NOW | RTLD_NOLOAD);
    if (handle) {
        auto get = reinterpret_cast<full_plugin_state* (*)()>(::dlsym(handle, "full_plugin_state_get"));
        full->state = get ? get() : nullptr;
        ::dlclose(handle); // still loaded by the manager
    }
    return full;
}

const zen::effects::Effect* effectById(const PluginManager& manager, const std::string& id) {
    for (const auto& fx : manager.contributions().effects) {
        if (fx->info().id == id) {
            return fx.get();
        }
    }
    return nullptr;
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

    void fullEffects() {
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression(QStringLiteral("used twice")));
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression(QStringLiteral("missing or too small")));
        const auto full = loadFull();
        QVERIFY(full->record);
        QVERIFY2(full->record->status == Status::Active, qPrintable(full->record->error));
        QVERIFY(full->state);
        QCOMPARE(full->state->started, 1);
        QVERIFY(full->record->contributions.startsWith(QStringLiteral("1 adjustment, 1 effect")));
        QCOMPARE(full->manager->contributions().effects.size(), std::size_t(2));

        const auto* invert = effectById(*full->manager, "plugin:org.zenolith.test.full/invert");
        QVERIFY(invert);
        QCOMPARE(invert->info().name, std::string("Test Invert"));
        QCOMPARE(invert->info().category, std::string("Adjustments"));
        QVERIFY(invert->info().hasDialog);
        const zen::core::PropertySchema schema = invert->schema();
        QCOMPARE(schema.size(), std::size_t(9));
        using zen::core::PropertyKind;
        const std::vector<PropertyKind> kinds = {PropertyKind::Int,   PropertyKind::Choice, PropertyKind::Bool,
                                                 PropertyKind::Double, PropertyKind::Angle, PropertyKind::Pan,
                                                 PropertyKind::Color, PropertyKind::Seed,   PropertyKind::Note};
        for (std::size_t i = 0; i < kinds.size(); ++i) {
            QCOMPARE(int(schema[i].kind), int(kinds[i]));
        }
        QCOMPARE(schema[1].choices, (std::vector<std::string>{"All", "Red only"}));
        QCOMPARE(schema[3].decimals, 2);
        QCOMPARE(int(schema[3].style), int(zen::core::SliderStyle::Lightness));
        QCOMPARE(schema[3].enabledBy, std::string("keep-alpha"));
        QCOMPARE(schema[4].tab, std::string("More"));
        QCOMPARE(schema[5].defaultPoint, (zen::core::PointF{0.25, -0.5}));
        QCOMPARE(schema[6].defaultColor, (zen::core::ColorBgra{10, 20, 30, 255}));
        QVERIFY(schema[6].colorAlpha);
        QCOMPARE(schema[7].buttonText, std::string("Reseed"));

        // Runs like a built-in effect, on several threads.
        const zen::core::ImageBuffer src(zen::core::Size{40, 300}, zen::core::ColorBgra{10, 20, 30, 255});
        zen::core::ImageBuffer dst;
        zen::core::PropertyValues values = zen::core::PropertyValues::defaults(schema);
        QVERIFY(zen::effects::runEffect(*invert, src, dst, values, {}, zen::core::Selection()));
        QCOMPARE(dst.at(0, 0), (zen::core::ColorBgra{245, 235, 225, 255}));
        QCOMPARE(dst.at(39, 299), (zen::core::ColorBgra{245, 235, 225, 255}));
        values.setNumber("channels", 1);
        QVERIFY(zen::effects::runEffect(*invert, src, dst, values, {}, zen::core::Selection()));
        QCOMPARE(dst.at(5, 5), (zen::core::ColorBgra{10, 20, 225, 255}));

        // prepare and release: once per run
        const auto* fill = effectById(*full->manager, "plugin:org.zenolith.test.full/fill");
        QVERIFY(fill);
        QCOMPARE(fill->info().category, std::string("Plugin Tests"));
        QCOMPARE(fill->info().shortcut, std::string("Ctrl+Alt+Shift+F9"));
        QVERIFY(!fill->info().hasDialog);
        zen::effects::EffectEnvironment env;
        env.primary = {1, 2, 3, 4};
        QVERIFY(zen::effects::runEffect(*fill, src, dst, {}, env, zen::core::Selection()));
        QCOMPARE(dst.at(20, 150), (zen::core::ColorBgra{1, 2, 3, 4}));
        QCOMPARE(full->state->prepared, 1);
        QCOMPARE(full->state->released, 1);
        QCOMPARE(full->state->env_width, 40);

        // Registering after zen_plugin_init is refused.
        QCOMPARE(full->state->stopped, 0);
        full->manager->shutdown();
        QCOMPARE(full->state->stopped, 1);
    }

    void fullFileType() {
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression(QStringLiteral("used twice")));
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression(QStringLiteral("missing or too small")));
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression(QStringLiteral("extensions and load are required")));
        const auto full = loadFull();
        QVERIFY2(full->record && full->record->status == Status::Active, full->record ? qPrintable(full->record->error) : "");
        QCOMPARE(full->record->contributions,
                 QStringLiteral("1 adjustment, 1 effect, 1 file type, 1 tool, 8 commands, 1 status bar item, 1 panel, "
                                "1 settings page"));
        QCOMPARE(full->manager->contributions().fileTypes.size(), std::size_t(1));

        zen::io::FileTypeRegistry registry = zen::io::FileTypeRegistry::createDefault();
        registry.add(zen::plugins::borrowFileType(*full->manager->contributions().fileTypes.front()));
        const zen::io::FileType* type = registry.byExtension("ztst2");
        QVERIFY(type);
        QCOMPARE(registry.byPath("a/b.ztst"), type);
        const zen::io::FileTypeInfo info = type->info();
        QCOMPARE(info.id, std::string("plugin:org.zenolith.test.full/ztst"));
        QCOMPARE(info.name, std::string("Zenolith Test"));
        QCOMPARE(info.extensions, (std::vector<std::string>{"ztst", "ztst2"}));
        QCOMPARE(info.mimeTypes, (std::vector<std::string>{"image/x-zenolith-test"}));
        QVERIFY(info.supportsLayers);
        QVERIFY(info.canSave);
        QCOMPARE(type->saveOptions().size(), std::size_t(2));

        // Two layers with properties, saved and read back.
        auto document = zen::core::Document::createBlank({3, 2}, {10, 20, 30, 255});
        zen::core::Layer top;
        top.name = "Top Ü";
        top.visible = false;
        top.opacity = 128;
        top.blendMode = zen::core::BlendMode::Screen;
        top.surface = zen::core::TiledSurface({3, 2});
        const zen::core::ColorBgra red{0, 0, 255, 255};
        top.surface.writeRect({1, 1, 1, 1}, &red, 1);
        document->addLayer(std::move(top));
        zen::core::PropertyValues options;
        options.setNumber("marker", 4);
        const zen::io::Bytes bytes = type->save(*document, options);
        QCOMPARE(full->state->saved, 1);
        QCOMPARE(full->state->saved_option, 4);
        QCOMPARE(full->state->saved_corner.r, uint8_t(30)); // the hidden layer is not mixed in
        QCOMPARE(registry.detect(bytes), type);

        const auto loaded = type->load(bytes);
        QCOMPARE(full->state->loaded, 1);
        QCOMPARE(loaded->size(), (zen::core::Size{3, 2}));
        QCOMPARE(loaded->layerCount(), 2);
        QCOMPARE(loaded->dpiX(), 150.0);
        QVERIFY(!loaded->isModified());
        const zen::core::Layer& back = loaded->layer(1);
        QCOMPARE(back.name, std::string("Top Ü"));
        QVERIFY(!back.visible);
        QCOMPARE(back.opacity, uint8_t(128));
        QCOMPARE(int(back.blendMode), int(zen::core::BlendMode::Screen));
        zen::core::ColorBgra pixel{};
        back.surface.readRect({1, 1, 1, 1}, &pixel, 1);
        QCOMPARE(pixel, red);
        loaded->layer(0).surface.readRect({2, 1, 1, 1}, &pixel, 1);
        QCOMPARE(pixel, (zen::core::ColorBgra{10, 20, 30, 255}));

        // Errors of the plugin reach the user as FormatError with its message.
        options.setNumber("fail", 1);
        QVERIFY_THROWS_EXCEPTION(zen::io::FormatError, (void)type->save(*document, options));
        try {
            (void)type->save(*document, options);
        } catch (const zen::io::FormatError& e) {
            QCOMPARE(QString::fromUtf8(e.what()), QStringLiteral("Saving failed on purpose."));
        }
        const zen::io::Bytes damaged(bytes.begin(), bytes.begin() + 30);
        try {
            (void)type->load(damaged);
            QFAIL("no error");
        } catch (const zen::io::FormatError& e) {
            QCOMPARE(QString::fromUtf8(e.what()), QStringLiteral("The ZTST file is damaged."));
        }
        full->manager->shutdown();
    }

    void examplePackage() {
        // The example, packed with the SDK's tool, installed and loaded
        QTemporaryDir dir;
        const QString package = dir.filePath(QStringLiteral("hello.zenplugin"));
        QCOMPARE(QProcess::execute(QStringLiteral(ZEN_PYTHON),
                                   {QStringLiteral(ZEN_ZENPLUGIN_TOOL), QStringLiteral("pack"), QStringLiteral(ZEN_EXAMPLE_FOLDER),
                                    QStringLiteral("-o"), package}),
                 0);
        QCOMPARE(QProcess::execute(QStringLiteral(ZEN_PYTHON),
                                   {QStringLiteral(ZEN_ZENPLUGIN_TOOL), QStringLiteral("check"), package}),
                 0);
        const zen::plugins::PackageInfo info = zen::plugins::inspectPackage(package);
        QVERIFY2(info.error.isEmpty(), qPrintable(info.error));
        QCOMPARE(info.id, QStringLiteral("org.example.hello"));
        QCOMPARE(info.version, QStringLiteral("1.0.0"));
        const QString root = dir.filePath(QStringLiteral("plugins"));
        QString error;
        QVERIFY2(zen::plugins::installPackage(package, root, &error), qPrintable(error));
        const QString folder = root + QStringLiteral("/org.example.hello");
        for (const QString& file : {QStringLiteral("manifest.json"), QStringLiteral("translations/de.json"),
                                    QStringLiteral("icons/hello.svg"),
                                    QStringLiteral("lib/") + zen::plugins::hostArchitecture() + QStringLiteral("/hello.so")}) {
            QVERIFY2(QFileInfo::exists(folder + u'/' + file), qPrintable(file));
        }
        // Installing again replaces it
        QVERIFY(zen::plugins::installPackage(package, root, &error));
        QCOMPARE(QDir(root).entryList(QDir::Dirs | QDir::NoDotAndDotDot | QDir::Hidden).size(), 1);

        PluginManager manager(inFolders({root}));
        manager.loadAll();
        const PluginRecord* record = find(manager, QStringLiteral("org.example.hello"));
        QVERIFY(record);
        QVERIFY2(record->status == Status::Active, qPrintable(record->error));
        QCOMPARE(record->contributions, QStringLiteral("1 adjustment, 1 command"));
        QVERIFY(record->deprecated.empty());
        const auto& command = manager.contributions().commands.front();
        QCOMPARE(command.menus, QStringList{QStringLiteral("Layers")});
        QVERIFY(command.commandBar);
        QVERIFY(command.icon.endsWith(QStringLiteral("/org.example.hello/icons/hello.svg")));
        // Warm Tone: +19 red, -19 blue at its default of 30
        const auto* warm = effectById(manager, "plugin:org.example.hello/warm-tone");
        QVERIFY(warm);
        const zen::core::ImageBuffer src(zen::core::Size{8, 8}, zen::core::ColorBgra{100, 100, 100, 255});
        zen::core::ImageBuffer dst;
        QVERIFY(zen::effects::runEffect(*warm, src, dst, zen::core::PropertyValues::defaults(warm->schema()), {},
                                        zen::core::Selection()));
        QCOMPARE(dst.at(3, 3), (zen::core::ColorBgra{81, 100, 119, 255}));
        manager.shutdown();
        QVERIFY(zen::plugins::removePluginFolder(folder, &error));
        QVERIFY(!QFileInfo::exists(folder));
    }

    void badPackages_data() {
        QTest::addColumn<QString>("script");
        QTest::addColumn<QString>("message");
        const QString manifest = QStringLiteral(
            R"('{"id": "org.bad", "name": "Bad", "version": "1", "api": "%1", "library": "bad.so"}')");
        const QString arch = zen::plugins::hostArchitecture();
        QTest::newRow("no zip") << QStringLiteral("open(out, 'wb').write(b'not a zip')") << QStringLiteral("not a plugin package");
        QTest::newRow("no manifest") << QStringLiteral("z.writestr('lib/%1/bad.so', b'x')").arg(arch)
                                     << QStringLiteral("no manifest.json");
        QTest::newRow("escapes") << QStringLiteral("z.writestr('manifest.json', %1); z.writestr('lib/%2/bad.so', b'x'); "
                                                   "z.writestr('../evil.txt', b'x')")
                                        .arg(manifest.arg(QStringLiteral("1.0")), arch)
                                 << QStringLiteral("not allowed");
        QTest::newRow("absolute") << QStringLiteral("z.writestr('manifest.json', %1); z.writestr('/tmp/evil', b'x')")
                                         .arg(manifest.arg(QStringLiteral("1.0")))
                                  << QStringLiteral("not allowed");
        QTest::newRow("symlink") << QStringLiteral("z.writestr('manifest.json', %1); i = zipfile.ZipInfo('lib/%2/bad.so'); "
                                                   "i.external_attr = 0o120777 << 16; z.writestr(i, '/etc/passwd')")
                                        .arg(manifest.arg(QStringLiteral("1.0")), arch)
                                 << QStringLiteral("not allowed");
        QTest::newRow("other architecture") << QStringLiteral("z.writestr('manifest.json', %1); z.writestr('lib/sparc/bad.so', b'x')")
                                                   .arg(manifest.arg(QStringLiteral("1.0")))
                                            << QStringLiteral("not made for this computer");
        QTest::newRow("newer API") << QStringLiteral("z.writestr('manifest.json', %1); z.writestr('lib/%2/bad.so', b'x')")
                                          .arg(manifest.arg(QStringLiteral("1.99")), arch)
                                   << QStringLiteral("needs plugin API 1.99");
        QTest::newRow("bad id") << QStringLiteral("z.writestr('manifest.json', %1.replace('org.bad', '../bad')); "
                                                  "z.writestr('lib/%2/bad.so', b'x')")
                                       .arg(manifest.arg(QStringLiteral("1.0")), arch)
                                << QStringLiteral("manifest.json");
    }

    void badPackages() {
        QFETCH(QString, script);
        QFETCH(QString, message);
        QTemporaryDir dir;
        const QString package = dir.filePath(QStringLiteral("bad.zenplugin"));
        const QString code = QStringLiteral("import sys, zipfile\nout = sys.argv[1]\n") +
                             (script.startsWith(QLatin1String("open(")) ? script
                                                                         : QStringLiteral("with zipfile.ZipFile(out, 'w') as z: ") + script);
        QCOMPARE(QProcess::execute(QStringLiteral(ZEN_PYTHON),
                                   {QStringLiteral("-c"), QString(code).replace(QStringLiteral("\\n"), QStringLiteral("\n")), package}),
                 0);
        const zen::plugins::PackageInfo info = zen::plugins::inspectPackage(package);
        QVERIFY2(info.error.contains(message), qPrintable(info.error));
        const QString root = dir.filePath(QStringLiteral("plugins"));
        QString error;
        QVERIFY(!zen::plugins::installPackage(package, root, &error));
        QCOMPARE(error, info.error);
        QVERIFY(!QFileInfo::exists(dir.filePath(QStringLiteral("evil.txt"))));
        QVERIFY(!QFileInfo::exists(root));
    }

private:
    QTemporaryDir m_config;
    std::unique_ptr<QTemporaryDir> m_root;
};

QTEST_GUILESS_MAIN(TestPlugins)
#include "tst_plugins.moc"
