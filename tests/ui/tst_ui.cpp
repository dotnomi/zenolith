// SPDX-License-Identifier: GPL-3.0-or-later
// UI tests (offscreen): icons, actions, main window, dialogs.
#include <zen/core/ImageOperations.h>
#include <zen/core/LayerOperations.h>
#include <zen/core/SelectionOperations.h>
#include <zen/io/FileAccess.h>
#include <zen/io/FileTypeRegistry.h>
#include <zen/render/CanvasView.h>
#include <zen/render/TileCache.h>
#include <zen/tools/ToolRegistry.h>
#include <zen/ui/ActionCatalog.h>
#include <zen/ui/ColorEditor.h>
#include <zen/ui/CrashReport.h>
#include <zen/ui/Dialogs.h>
#include <zen/ui/DisplayProfile.h>
#include <zen/ui/EffectDialog.h>
#include <zen/ui/Integration.h>
#include <zen/ui/BuildInfo.h>
#include <zen/ui/DesktopIntegration.h>
#include <zen/ui/Language.h>
#include <zen/ui/Translate.h>
#include <zen/ui/SettingsDialog.h>
#include <zen/ui/PluginRepositoryDialog.h>
#include <zen/ui/PluginSources.h>
#include <zen/ui/PropertyForm.h>
#include <zen/ui/LineIcon.h>
#include <zen/ui/MainWindow.h>
#include <zen/ui/Panels.h>
#include <zen/ui/Recovery.h>
#include <zen/ui/FieldWidgets.h>
#include <zen/ui/UpdateDialog.h>
#include <zen/ui/WhatsNew.h>
#include <zen/ui/Shell.h>
#include <zen/ui/Theme.h>
#include <zen/ui/Widgets.h>
#include <zen/plugins/ElfImports.h>
#include <zen/plugins/PluginManager.h>

#include "full_plugin.h"

#include <dlfcn.h>

#include <QAbstractButton>
#include <QGridLayout>
#include <QTabWidget>
#include <QListWidget>
#include <QTreeWidget>
#include <QProgressBar>
#include <QAccessible>
#include <QAbstractSlider>
#include <QAbstractSpinBox>
#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QColorSpace>
#include <QComboBox>
#include <QRegularExpression>
#include <QImageReader>
#include <QSlider>
#include <QStandardPaths>
#include <QSysInfo>
#include <QDate>
#include <QProcess>
#include <QJsonArray>
#include <QTimer>
#include <QPlainTextEdit>
#include <QUrlQuery>
#include <QDir>
#include <QFile>
#include <QDoubleSpinBox>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMenuBar>
#include <QMouseEvent>
#include <QPainter>
#include <QScreen>
#include <QScopeGuard>
#include <QScrollBar>
#include <QRadioButton>
#include <QToolTip>
#include <QAbstractItemView>
#include <QSettings>
#include <QJsonObject>
#include <QJsonDocument>
#include <QCryptographicHash>
#include <QSpinBox>
#include <QScopeGuard>
#include <QTemporaryDir>
#include <QPushButton>
#include <QMimeData>
#include <QUrl>
#include <QDropEvent>
#include <QElapsedTimer>
#include <QScrollArea>
#include <QFileDialog>
#include <QFile>
#include <QPrinter>
#include <thread>
#include <zen/core/Shapes.h>
#include <zen/core/Stroke.h>
#include <zen/core/Compositor.h>
#include <QTest>
#include <QUrlQuery>
#include <QPlainTextEdit>

#include <set>

#include <openssl/evp.h>

using namespace zen;
using namespace zen::ui;

namespace {

/// Saves screenshots when ZEN_SCREENSHOT_DIR is set (for visual inspection).
void maybeSaveShot(QWidget& widget, const QString& name) {
    const QString dir = qEnvironmentVariable("ZEN_SCREENSHOT_DIR");
    if (!dir.isEmpty()) {
        widget.grab().save(QDir(dir).filePath(name + QStringLiteral(".png")));
    }
}

/// Signs update manifests for the test (Ed25519, OpenSSL).
struct UpdateTestKey {
    EVP_PKEY* key = nullptr;
    UpdateTestKey() {
        EVP_PKEY_CTX* ctx = EVP_PKEY_CTX_new_id(EVP_PKEY_ED25519, nullptr);
        EVP_PKEY_keygen_init(ctx);
        EVP_PKEY_keygen(ctx, &key);
        EVP_PKEY_CTX_free(ctx);
    }
    ~UpdateTestKey() { EVP_PKEY_free(key); }
    UpdateTestKey(const UpdateTestKey&) = delete;
    UpdateTestKey& operator=(const UpdateTestKey&) = delete;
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

QAction* findMenu(QMenuBar* bar, const QString& title) {
    for (QAction* a : bar->actions()) {
        if (a->text() == title) {
            return a;
        }
    }
    return nullptr;
}

} // namespace

namespace {

/// The full test plugin (tests/plugins/full_plugin.c) in its own folder, loaded, with its state.
struct FullPluginFixture {
    QTemporaryDir dir;
    QString folder;
    std::unique_ptr<zen::plugins::PluginManager> manager;
    full_plugin_state* state = nullptr;

    FullPluginFixture() {
        // The plugin tries out wrong uses of the API on purpose.
        for (int i = 0; i < 6; ++i) {
            QTest::ignoreMessage(QtWarningMsg, QRegularExpression(QStringLiteral("misuses the API")));
        }
        folder = dir.filePath(QStringLiteral("org.zenolith.test.full"));
        const QString lib = folder + QStringLiteral("/lib/") + zen::plugins::hostArchitecture();
        QDir().mkpath(lib);
        QDir().mkpath(folder + QStringLiteral("/icons"));
        QDir().mkpath(folder + QStringLiteral("/translations"));
        QFile::copy(QStringLiteral(ZEN_TEST_PLUGINS "/full.so"), lib + QStringLiteral("/plugin.so"));
        auto write = [this](const QString& name, const QByteArray& data) {
            QFile file(folder + u'/' + name);
            file.open(QIODevice::WriteOnly);
            file.write(data);
        };
        write(QStringLiteral("manifest.json"),
              R"({"id": "org.zenolith.test.full", "name": "Full", "version": "2.0.0", "api": "1.0", "library": "plugin.so"})");
        write(QStringLiteral("icons/generate.svg"),
              R"(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 24 24"><path d="M4 4h16v16H4z"/></svg>)");
        write(QStringLiteral("translations/%1.json").arg(currentLanguage()),
              R"({"Hello from the plugin": "Translated hello"})");
        zen::plugins::PluginOptions options;
        options.directories = {dir.path()};
        manager = std::make_unique<zen::plugins::PluginManager>(options);
        manager->loadAll();
        if (void* handle = ::dlopen(QFile::encodeName(lib + QStringLiteral("/plugin.so")).constData(), RTLD_NOW | RTLD_NOLOAD)) {
            auto get = reinterpret_cast<full_plugin_state* (*)()>(::dlsym(handle, "full_plugin_state_get"));
            state = get ? get() : nullptr;
            ::dlclose(handle);
        }
    }
    ~FullPluginFixture() { manager->shutdown(); }

    [[nodiscard]] static QString id(const char* local) {
        return QStringLiteral("plugin:org.zenolith.test.full/") + QLatin1String(local);
    }
};

QMenu* menuNamed(QWidget* parent, const QString& name) {
    for (QMenu* m : parent->findChildren<QMenu*>(Qt::FindDirectChildrenOnly)) {
        if (m->objectName() == name) {
            return m;
        }
    }
    return nullptr;
}

} // namespace

/// GitHub on disk: releases of the example plugin, a catalog, and the environment variables that
/// point PluginSources there.
struct FakeGitHub {
    QTemporaryDir dir;
    QByteArray oldApi = qgetenv("ZEN_PLUGIN_GITHUB_API");
    QByteArray oldPages = qgetenv("ZEN_PLUGIN_PAGES_URL");
    FakeGitHub() {
        qputenv("ZEN_PLUGIN_GITHUB_API", QUrl::fromLocalFile(dir.filePath(QStringLiteral("api"))).toString().toUtf8());
        qputenv("ZEN_PLUGIN_PAGES_URL", QUrl::fromLocalFile(dir.filePath(QStringLiteral("pages"))).toString().toUtf8());
        setOfficial({});
    }
    ~FakeGitHub() {
        qputenv("ZEN_PLUGIN_GITHUB_API", oldApi);
        qputenv("ZEN_PLUGIN_PAGES_URL", oldPages);
    }
    static void write(const QString& path, const QByteArray& data) {
        QDir().mkpath(QFileInfo(path).absolutePath());
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write(data);
    }
    /// Writes catalog.json of "owner/name" (published like GitHub Pages).
    void setCatalog(const QString& repository, const QString& name, const QJsonArray& plugins,
                    const QJsonArray& blocked = {}) {
        write(dir.filePath(QStringLiteral("pages/%1/catalog.json").arg(repository)),
              QJsonDocument(QJsonObject{{QStringLiteral("format"), 1},
                                        {QStringLiteral("name"), name},
                                        {QStringLiteral("plugins"), plugins},
                                        {QStringLiteral("blocked"), blocked}})
                  .toJson());
    }
    void setOfficial(const QJsonArray& plugins, const QJsonArray& blocked = {}) {
        setCatalog(QStringLiteral("dotnomi/zenolith-plugin-catalog"), QStringLiteral("Zenolith Plugins"), plugins, blocked);
    }
    QString packagePath(const QString& version) const {
        return dir.filePath(QStringLiteral("dl/v%1/org.example.hello-%1.zenplugin").arg(version));
    }
    /// A catalog entry of a version published before (`sha256` replaces its checksum).
    QJsonObject catalogVersion(const QString& version, const QString& architecture = zen::plugins::hostArchitecture(),
                               const QString& sha256 = {}) const {
        QFile packed(packagePath(version));
        const QByteArray sum = packed.open(QIODevice::ReadOnly)
                                   ? QCryptographicHash::hash(packed.readAll(), QCryptographicHash::Sha256).toHex()
                                   : QByteArray();
        return {{QStringLiteral("version"), version},
                {QStringLiteral("api"), QStringLiteral("1.0")},
                {QStringLiteral("architectures"), QJsonArray{architecture}},
                {QStringLiteral("url"), QUrl::fromLocalFile(packagePath(version)).toString()},
                {QStringLiteral("sha256"), sha256.isEmpty() ? QString::fromLatin1(sum) : sha256}};
    }
    static QJsonObject catalogPlugin(const QJsonArray& versions, bool closed = false) {
        return {{QStringLiteral("id"), QStringLiteral("org.example.hello")},
                {QStringLiteral("name"), QStringLiteral("Hello")},
                {QStringLiteral("description"), QStringLiteral("Says hello.")},
                {QStringLiteral("author"), QStringLiteral("Example Author")},
                {QStringLiteral("license"), QStringLiteral("MIT")},
                {QStringLiteral("repository"), QStringLiteral("example/hello")},
                {QStringLiteral("source"), closed ? QStringLiteral("closed") : QStringLiteral("open")},
                {QStringLiteral("versions"), versions}};
    }
    /// Publishes the example as release v<version> of example/hello. `badSum`: a wrong checksum.
    bool publish(const QString& version, bool badSum = false) {
        const QString folder = dir.filePath(QStringLiteral("src-%1/org.example.hello").arg(version));
        QDir().mkpath(folder);
        if (QProcess::execute(QStringLiteral("cp"), {QStringLiteral("-r"), QStringLiteral(ZEN_EXAMPLE_FOLDER "/."), folder}) != 0) {
            return false;
        }
        QFile manifest(folder + QStringLiteral("/manifest.json"));
        if (!manifest.open(QIODevice::ReadOnly)) {
            return false;
        }
        QJsonObject m = QJsonDocument::fromJson(manifest.readAll()).object();
        manifest.close();
        m.insert(QStringLiteral("version"), version);
        write(folder + QStringLiteral("/manifest.json"), QJsonDocument(m).toJson());
        const QString name = QStringLiteral("org.example.hello-%1.zenplugin").arg(version);
        const QString package = packagePath(version);
        QDir().mkpath(QFileInfo(package).absolutePath());
        if (QProcess::execute(QStringLiteral(ZEN_PYTHON),
                              {QStringLiteral(ZEN_ZENPLUGIN_TOOL), QStringLiteral("pack"), folder, QStringLiteral("-o"), package}) != 0) {
            return false;
        }
        QFile packed(package);
        if (!packed.open(QIODevice::ReadOnly)) {
            return false;
        }
        QByteArray sum = QCryptographicHash::hash(packed.readAll(), QCryptographicHash::Sha256).toHex();
        if (badSum) {
            sum.fill('0');
        }
        write(package + QStringLiteral(".sha256"), sum + "  " + name.toUtf8() + "\n");
        QJsonArray assets;
        for (const QString& asset : {name, name + QStringLiteral(".sha256")}) {
            assets.append(QJsonObject{{QStringLiteral("name"), asset},
                                      {QStringLiteral("browser_download_url"),
                                       QUrl::fromLocalFile(QFileInfo(package).absolutePath() + u'/' + asset).toString()}});
        }
        const QJsonObject release{{QStringLiteral("tag_name"), QStringLiteral("v") + version},
                                  {QStringLiteral("html_url"), QStringLiteral("https://github.com/example/hello/releases")},
                                  {QStringLiteral("assets"), assets}};
        write(dir.filePath(QStringLiteral("api/repos/example/hello/releases/latest")), QJsonDocument(release).toJson());
        return true;
    }
};

/// Clicks `button` in the next message box, looking without blocking: the box may only open once
/// a download has finished. `text` gets what the box says.
void answerLater(const QString& button, QString* text = nullptr) {
    // Only the pending timers own the function (no cycle through its own capture).
    auto look = std::make_shared<std::function<void(int)>>();
    *look = [button, text, weak = std::weak_ptr<std::function<void(int)>>(look)](int tries) {
        QWidget* modal = QApplication::activeModalWidget();
        if (!modal || qobject_cast<SettingsDialog*>(modal)) {
            if (tries > 0) {
                QTimer::singleShot(20, [again = weak.lock(), tries] { (*again)(tries - 1); });
            }
            return;
        }
        if (text) {
            QStringList all;
            for (auto* l : modal->findChildren<QLabel*>()) {
                all << l->text();
            }
            *text = all.join(u'\n');
        }
        for (auto* b : modal->findChildren<QPushButton*>()) {
            if (b->text() == button) {
                b->click();
                return;
            }
        }
        qobject_cast<QDialog*>(modal)->reject();
    };
    QTimer::singleShot(0, [look] { (*look)(500); });
}

/// Version in the manifest.json of a plugin folder.
QString inspectVersion(const QString& folder) {
    QFile file(folder + QStringLiteral("/manifest.json"));
    return file.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(file.readAll()).object().value(QLatin1String("version")).toString()
                                          : QString();
}

class TestUi : public QObject {
    Q_OBJECT

    QTemporaryDir m_config;
    QTemporaryDir m_recovery; ///< crash recovery files of the test windows

private slots:
    void initTestCase() {
        QLocale::setDefault(QLocale(QLocale::German, QLocale::Germany));
        Theme::apply(ThemeKind::Light);
        // Own, empty settings: tests do not depend on the user's configuration.
        QVERIFY(m_config.isValid());
        QSettings::setPath(QSettings::NativeFormat, QSettings::UserScope, m_config.path());
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, m_config.path());
        QVERIFY(m_recovery.isValid());
        qputenv("ZEN_RECOVERY_DIR", m_recovery.path().toUtf8());
        installAccessibleNameFallback(); // like main.cpp
    }

    // --- Icons --------------------------------------------------------------------------------

    void allIconsParse() {
        const QStringList files = QDir(QStringLiteral(":/icons")).entryList({QStringLiteral("*.svg")});
        QVERIFY2(files.size() >= 70, qPrintable(QStringLiteral("only %1 icons").arg(files.size())));
        for (const QString& file : files) {
            QFile f(QStringLiteral(":/icons/") + file);
            QVERIFY(f.open(QIODevice::ReadOnly));
            QString error;
            const auto icon = LineIcon::parse(f.readAll(), &error);
            QVERIFY2(!icon->isEmpty(), qPrintable(file + QStringLiteral(": ") + error));
            const QRectF b = icon->bounds();
            QVERIFY2(b.left() >= -0.5 && b.top() >= -0.5 && b.right() <= 16.5 && b.bottom() <= 16.5, qPrintable(file));
        }
    }

    void pathParserSyntax() {
        bool ok = false;
        // Compact numbers ("1.5.5" = 1.5, 0.5), relative commands, implicit lineto, arcs.
        const QPainterPath p = LineIcon::parsePath(u"M1.5.5l2 0 0 2h-2z", &ok);
        QVERIFY(ok);
        QCOMPARE(p.elementAt(0).x, 1.5);
        QCOMPARE(p.elementAt(0).y, 0.5);
        QCOMPARE(QPointF(p.elementAt(2)), QPointF(3.5, 2.5));
        // Almost closed arc with the large-arc flag = full circle with radius 3.
        const QRectF circle = LineIcon::parsePath(u"M8 8a3 3 0 1 1 0 .01", &ok).boundingRect();
        QVERIFY(ok);
        QVERIFY2(std::abs(circle.width() - 6.0) < 0.05 && std::abs(circle.height() - 6.0) < 0.05,
                 qPrintable(QStringLiteral("%1 × %2").arg(circle.width()).arg(circle.height())));
        // Semicircle from (0,0) to (4,0): height = radius 2.
        const QRectF half = LineIcon::parsePath(u"M0 0A2 2 0 0 1 4 0", &ok).boundingRect();
        QVERIFY(ok);
        QVERIFY(std::abs(half.width() - 4.0) < 0.05 && std::abs(half.height() - 2.0) < 0.05);
        (void)LineIcon::parsePath(u"M1 1 L", &ok);
        QVERIFY(!ok);
        (void)LineIcon::parsePath(u"1 1", &ok);
        QVERIFY(!ok);
    }

    void iconRendersPixels() {
        QImage img(32, 32, QImage::Format_ARGB32_Premultiplied);
        img.fill(Qt::transparent);
        QPainter p(&img);
        paintIcon(p, QStringLiteral("zoom"), QRectF(0, 0, 32, 32), Qt::black);
        p.end();
        int inked = 0;
        for (int y = 0; y < 32; ++y) {
            for (int x = 0; x < 32; ++x) {
                inked += qAlpha(img.pixel(x, y)) > 0;
            }
        }
        QVERIFY(inked > 40);
    }

    // --- Actions ------------------------------------------------------------------------------

    void shortcutsAreUnique() {
        std::set<QString> seen;
        for (const ActionSpec& spec : ActionCatalog::actionSpecs()) {
            if (spec.shortcut.isEmpty()) {
                continue;
            }
            const QString normalized = QKeySequence(spec.shortcut).toString();
            QVERIFY2(!normalized.isEmpty(), qPrintable(spec.id));
            QVERIFY2(seen.insert(normalized).second, qPrintable(spec.id + QStringLiteral(" duplicate: ") + normalized));
        }
    }

    void menuItemsExist() {
        std::set<QString> ids;
        for (const ActionSpec& spec : ActionCatalog::actionSpecs()) {
            QVERIFY2(ids.insert(spec.id).second, qPrintable(spec.id));
        }
        std::function<void(const std::vector<MenuItemSpec>&)> check = [&](const std::vector<MenuItemSpec>& items) {
            for (const MenuItemSpec& item : items) {
                if (item.kind == MenuItemSpec::Kind::Action) {
                    QVERIFY2(ids.contains(item.actionId), qPrintable(item.actionId));
                } else if (item.kind == MenuItemSpec::Kind::Submenu) {
                    check(item.items);
                }
            }
        };
        QCOMPARE(int(ActionCatalog::menuSpecs().size()), 7);
        for (const MenuSpec& menu : ActionCatalog::menuSpecs()) {
            check(menu.items);
        }
    }

    // --- Main window --------------------------------------------------------------------------

    void mainWindowStructure() {
        MainWindow w({true});
        w.resize(1280, 800);
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        QTest::qWait(50);

        auto* bar = w.findChild<QMenuBar*>();
        QVERIFY(bar);
        for (const char* title : {"&File", "&Edit", "&View", "&Image", "&Layers", "&Adjustments", "Effe&cts"}) {
            QVERIFY2(findMenu(bar, QString::fromUtf8(title)), title);
        }
        // Implemented items are enabled, the rest stays visible but disabled.
        QVERIFY(w.actions().action(QStringLiteral("FILE-01"))->isEnabled());
        QVERIFY(w.actions().action(QStringLiteral("VIEW-01"))->isEnabled());
        QVERIFY(w.actions().action(QStringLiteral("FILE-08"))->isEnabled());
        QVERIFY(w.actions().action(QStringLiteral("FILE-04"))->isEnabled());
        QVERIFY(w.actions().action(QStringLiteral("FX-REND-01"))->isEnabled());
        QVERIFY(!w.actions().action(QStringLiteral("FX-MISC-01"))->isEnabled()); // no effect applied yet
        QVERIFY(!w.actions().action(QStringLiteral("EDIT-01"))->isEnabled()); // nothing to undo

        QVERIFY(w.document());
        QCOMPARE(w.document()->size(), (core::Size{800, 600}));
        QCOMPARE(w.documentName(), QStringLiteral("Untitled"));
        QCOMPARE(w.canvas()->scale(), 1.0);
        QVERIFY(w.findChild<ImageTab*>()->isVisible());
        QCOMPARE(w.imageCount(), 1);
        maybeSaveShot(w, QStringLiteral("mainwindow"));

        // "Image" menu for visual inspection
        QMenu* image = findMenu(bar, QStringLiteral("&Image"))->menu();
        image->popup(QPoint(200, 40));
        QTest::qWait(50);
        maybeSaveShot(*image, QStringLiteral("menu-image"));
        image->hide();
    }

    void headerTabsAndOverflowingOptions() {
        // Images in their own bar right of the command bar (whole tabs only, current one visible), the
        // tool options below across the full width: too long → scroll instead of squeezing
        QTemporaryDir tmp;
        QStringList files;
        for (int i = 0; i < 8; ++i) {
            QImage img(40, 30, QImage::Format_ARGB32);
            img.fill(QColor::fromHsv(i * 40, 200, 200));
            files << tmp.filePath(QStringLiteral("image%1.png").arg(i));
            QVERIFY(img.save(files.back()));
        }
        MainWindow w({true});
        w.resize(1000, 700);
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        w.openFiles(files);
        QTest::qWait(100);
        auto* tabs = w.findChild<ImageTabBar*>();
        QVERIFY(tabs);
        QCOMPARE(tabs->count(), 8); // the untouched start image is replaced
        auto* tabScroll = tabs->findChild<QScrollArea*>();
        const int step = tokens::metrics::imageTabWidth + 6;
        QCOMPARE((tabScroll->width() + 6) % step, 0); // whole tabs only
        // As many tabs as the free width allows: one more would not fit next to the command bar
        const int shownTabs = (tabScroll->width() + 6) / step;
        QVERIFY(shownTabs >= 1 && shownTabs < 8);
        auto* commandBar = w.findChild<CommandBar*>();
        QVERIFY(commandBar);
        const int freeRight = w.width() - commandBar->mapTo(&w, QPoint(commandBar->width(), 0)).x();
        QVERIFY(freeRight - tabs->width() < step + 10 + 10); // less than one tab left over (spacing, margin)
        w.resize(1600, 700);
        QTest::qWait(100);
        QVERIFY((tabScroll->width() + 6) / step > shownTabs); // wider window: more tabs
        w.resize(1000, 700);
        QTest::qWait(100);
        ImageTab* current = tabs->tab(tabs->currentIndex());
        const QRect shown(tabScroll->viewport()->mapToGlobal(QPoint(0, 0)), tabScroll->viewport()->size());
        QVERIFY(shown.contains(QRect(current->mapToGlobal(QPoint(0, 0)), current->size())));
        // Tabs sit next to the command bar, not next to the tool options
        auto* strip = w.findChild<OverflowStrip*>();
        QVERIFY(strip);
        QVERIFY(tabs->mapTo(&w, QPoint(0, tabs->height())).y() <= strip->mapTo(&w, QPoint(0, 0)).y());

        w.setTool(QStringLiteral("shapes")); // Shapes: long options bar
        QTest::qWait(50);
        auto* options = w.findChild<OptionsBar*>();
        QVERIFY(options);
        QVERIFY(options->width() >= options->sizeHint().width()); // not squeezed
        QVERIFY(strip->overflowing());
        auto* right = strip->findChild<QWidget*>(QStringLiteral("overflowRight"));
        QVERIFY(right && right->isVisible());
        QEvent enter(QEvent::Enter);
        QCoreApplication::sendEvent(right, &enter);
        QTRY_VERIFY(strip->offset() > 0); // hovering scrolls the bar
        QEvent leave(QEvent::Leave);
        QCoreApplication::sendEvent(right, &leave);
        auto* left = strip->findChild<QWidget*>(QStringLiteral("overflowLeft"));
        QTRY_VERIFY(left->isVisible());
        for (int i = 0; i < 8; ++i) {
            w.document()->history().setClean();
            w.actions().action(QStringLiteral("FILE-09"))->trigger(); // close without prompting
        }
    }

    void zoomActions() {
        MainWindow w({true});
        w.resize(1280, 800);
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        QTest::qWait(50);
        w.actions().action(QStringLiteral("VIEW-01"))->trigger();
        QCOMPARE(w.canvas()->scale(), 1.5);
        w.actions().action(QStringLiteral("VIEW-02"))->trigger();
        w.actions().action(QStringLiteral("VIEW-02"))->trigger();
        QCOMPARE(w.canvas()->scale(), 0.66);
        w.actions().action(QStringLiteral("VIEW-05"))->trigger();
        QCOMPARE(w.canvas()->scale(), 1.0);
        // Ctrl++ via the shortcut
        QTest::keyClick(w.canvas(), Qt::Key_Plus, Qt::ControlModifier);
        QCOMPARE(w.canvas()->scale(), 1.5);
        auto* chip = w.findChild<QWidget*>(QStringLiteral("zoomChip"));
        QVERIFY(chip);
        QCOMPARE(chip->accessibleName(), QStringLiteral("150 %"));
    }

    void toolShortcuts() {
        MainWindow w({true});
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        QTest::qWait(50);
        QCOMPARE(w.currentToolId(), QStringLiteral("paintbrush")); // default tool as in the original
        QTest::keyClick(w.canvas(), Qt::Key_Z);
        QCOMPARE(w.currentToolId(), QStringLiteral("zoom"));
        QTest::keyClick(w.canvas(), Qt::Key_B);
        QCOMPARE(w.currentToolId(), QStringLiteral("paintbrush"));
        QTest::keyClick(w.canvas(), Qt::Key_T); // Text: without active input the shortcut still works
        QCOMPARE(w.currentToolId(), QStringLiteral("text"));
        QTest::keyClick(w.canvas(), Qt::Key_H);
        QCOMPARE(w.currentToolId(), QStringLiteral("pan"));
        auto* zoomButton = w.findChild<QAbstractButton*>(QStringLiteral("zoom"));
        QVERIFY(zoomButton);
        QTest::mouseClick(zoomButton, Qt::LeftButton);
        QCOMPARE(w.currentToolId(), QStringLiteral("zoom"));
        QVERIFY(zoomButton->isChecked());
        // Phase 4: all tools present
        for (const char* id : {"text", "clone-stamp", "recolor", "line-curve", "shapes", "gradient"}) {
            auto* button = w.findChild<QAbstractButton*>(QString::fromLatin1(id));
            QVERIFY2(button && button->isEnabled(), id);
        }
    }

    void panelToggles() {
        MainWindow w({true});
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        auto* history = w.findChild<HistoryPanel*>();
        QVERIFY(history && history->isVisible());
        QTest::keyClick(w.canvas(), Qt::Key_F6);
        QVERIFY(!history->isVisible());
        QVERIFY(!w.actions().action(QStringLiteral("WIN-HIST"))->isChecked());
        QTest::keyClick(w.canvas(), Qt::Key_F6);
        QVERIFY(history->isVisible());
        emit history->closeRequested();
        QVERIFY(!history->isVisible());
        QVERIFY(!w.actions().action(QStringLiteral("WIN-HIST"))->isChecked());
    }

    void flattenUndoRedo() {
        MainWindow w({true});
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        core::Document* doc = w.document();
        QVERIFY(!w.actions().action(QStringLiteral("IMG-10"))->isEnabled());
        core::Layer layer;
        layer.name = "Layer 2";
        layer.surface = core::TiledSurface(doc->size());
        doc->addLayer(std::move(layer));
        QVERIFY(w.actions().action(QStringLiteral("IMG-10"))->isEnabled());
        QTest::keyClick(w.canvas(), Qt::Key_F, Qt::ControlModifier | Qt::ShiftModifier);
        QCOMPARE(doc->layerCount(), 1);
        QVERIFY(doc->isModified());
        QVERIFY(w.windowTitle().contains(QStringLiteral("•")));
        QVERIFY(w.actions().action(QStringLiteral("EDIT-01"))->isEnabled());
        QTest::keyClick(w.canvas(), Qt::Key_Z, Qt::ControlModifier);
        QCOMPARE(doc->layerCount(), 2);
        QVERIFY(!doc->isModified());
        QTest::keyClick(w.canvas(), Qt::Key_Y, Qt::ControlModifier);
        QCOMPARE(doc->layerCount(), 1);
        doc->history().setClean();
    }

    void crashRecovery() {
        // SHELL-13: the backup of a crashed session is offered on the next start.
        QTemporaryDir dir;
        const auto registry = io::FileTypeRegistry::createDefault();
        const io::FileType& pdn = *registry.byId("pdn");
        auto source = core::Document::createBlank({40, 30}, core::ColorBgra::fromRgba(200, 10, 20));
        {
            // Stores created within the same millisecond still get sessions of their own.
            std::vector<std::unique_ptr<RecoveryStore>> quick;
            for (int i = 0; i < 200; ++i) {
                quick.push_back(std::make_unique<RecoveryStore>(dir.path()));
                QVERIFY(quick.back()->isActive());
            }
        }
        {
            RecoveryStore crashed(dir.path());
            QVERIFY(crashed.isActive());
            QVERIFY(crashed.save(1, *source, pdn, QStringLiteral("/tmp/image.png"), QStringLiteral("png"),
                                 QStringLiteral("image.png")));
            RecoveryStore running(dir.path());
            QVERIFY2(running.orphans().isEmpty(), "session still running, must not be offered");
            QCOMPARE(QFileInfo(dir.filePath(QDir(dir.path()).entryList({QStringLiteral("*.pdn")}).value(0)))
                         .permissions() & (QFile::ReadGroup | QFile::ReadOther),
                     QFileDevice::Permissions());
        } // without finish(): like a crash, the backup stays behind

        RecoveryStore next(dir.path());
        const QList<RecoveryEntry> orphans = next.orphans();
        QCOMPARE(orphans.size(), 1);
        QCOMPARE(orphans[0].originalPath, QStringLiteral("/tmp/image.png"));
        QCOMPARE(orphans[0].typeId, QStringLiteral("png"));
        QCOMPARE(orphans[0].name, QStringLiteral("image.png"));

        QTemporaryDir own;
        qputenv("ZEN_RECOVERY_DIR", own.path().toUtf8());
        {
            MainWindow w({false});
            w.show();
            QVERIFY(QTest::qWaitForWindowExposed(&w));
            QVERIFY(w.restoreImage(orphans[0]));
            QCOMPARE(w.imageCount(), 1); // replaces the untouched start image
            QCOMPARE(w.document()->size(), (core::Size{40, 30}));
            QCOMPARE(w.document()->layer(0).surface.pixel(5, 5), core::ColorBgra::fromRgba(200, 10, 20));
            QVERIFY(w.document()->isModified());
            QCOMPARE(w.documentName(), QStringLiteral("image.png"));
            RecoveryStore::discard(orphans[0]);
            QVERIFY(next.orphans().isEmpty());

            // The window backs up by itself and cleans up on a normal exit.
            w.autosaveNow();
            QCOMPARE(QDir(own.path()).entryList({QStringLiteral("*.pdn")}).size(), 1);
            w.document()->history().setClean();
            QVERIFY(w.close());
            QCOMPARE(QDir(own.path()).entryList(QDir::Files).size(), 0);
        }
        qputenv("ZEN_RECOVERY_DIR", m_recovery.path().toUtf8());
    }

    void whatsNewDialog() {
        // HELP-NEWS: the changelog from changelog/ is built in, in both languages.
        const QList<ChangelogRelease> de = changelog(false);
        const QList<ChangelogRelease> en = changelog(true);
        QVERIFY(!de.isEmpty());
        QCOMPARE(de.size(), en.size());
        QVERIFY(!de.front().entries.isEmpty());
        QVERIFY(de.front().entries.front().title != en.front().entries.front().title);
        for (const ChangelogEntry& e : de.front().entries) {
            QVERIFY(!e.title.isEmpty() && !e.text.isEmpty());
            QVERIFY(QDate::fromString(e.date, Qt::ISODate).isValid());
        }
        // Badges: version of the release, otherwise nightly with the id of the commit that added it
        ChangelogEntry released{QStringLiteral("2026-12-01"), QStringLiteral("fixed"), {}, QStringLiteral("A"),
                                QStringLiteral("Text"), QStringLiteral("2026.12.40"), QString()};
        QCOMPARE(changelogBadge(released), QStringLiteral("2026.12.40"));
        ChangelogEntry nightly = released;
        nightly.release.clear();
        QCOMPARE(changelogBadge(nightly), QStringLiteral("Nightly"));
        nightly.commit = QStringLiteral("2eef3d2");
        QCOMPARE(changelogBadge(nightly), QStringLiteral("Nightly · 2eef3d2"));

        // By day, newest first; within a day new, improved, fixed, removed
        auto entry = [](const char* date, const char* kind, const char* title, const char* release) {
            return ChangelogEntry{QString::fromLatin1(date), QString::fromLatin1(kind), {}, QString::fromLatin1(title),
                                  QStringLiteral("Some text"), QString::fromLatin1(release), QString()};
        };
        const QList<ChangelogRelease> sample = {
            {QString(), QString(),
             {entry("2026-12-19", "removed", "Gone", ""), entry("2026-12-19", "fixed", "Repaired", ""),
              entry("2026-12-19", "new", "Fresh", ""), entry("2026-12-18", "improved", "Better", "")}},
            {QStringLiteral("2026.11.30"), QStringLiteral("2026-11-28"),
             {entry("2026-11-28", "fixed", "Old fix", "2026.11.30"), entry("2026-12-19", "improved", "Same day", "2026.11.30")}}};
        const QList<ChangelogDay> days = changelogDays(sample);
        QCOMPARE(days.size(), 3);
        QCOMPARE(days[0].date, QDate(2026, 12, 19));
        QCOMPARE(days[2].date, QDate(2026, 11, 28));
        QStringList kinds;
        for (const ChangelogEntry& e : days[0].entries) {
            kinds << e.kind;
        }
        QCOMPARE(kinds, (QStringList{QStringLiteral("new"), QStringLiteral("improved"), QStringLiteral("fixed"),
                                     QStringLiteral("removed")}));
        QCOMPARE(changelogDays(sample, QStringLiteral("REPAIRED")).size(), 1);             // title, case ignored
        QCOMPARE(changelogDays(sample, QStringLiteral("2026.11.30")).size(), 2);           // release badge
        QCOMPARE(changelogDays(sample, QStringLiteral("nightly")).front().entries.size(), 3);
        QCOMPARE(changelogDays(sample, QString(), QStringLiteral("fixed")).size(), 2);     // kind filter
        QVERIFY(changelogDays(sample, QStringLiteral("no such change")).isEmpty());

        // The installed version is shown, so that the list can be read against it
        const QString previousVersion = QApplication::applicationVersion();
        QApplication::setApplicationVersion(QStringLiteral("2026.12.23-dev"));
        WhatsNewDialog dialog(nullptr);
        QApplication::setApplicationVersion(previousVersion);
        dialog.show();
        QVERIFY(QTest::qWaitForWindowExposed(&dialog));
        auto* installed = dialog.findChild<QLabel*>(QStringLiteral("installedVersion"));
        QVERIFY(installed && installed->isVisible());
        QCOMPARE(installed->text(), QStringLiteral("2026.12.23-dev"));
        maybeSaveShot(dialog, QStringLiteral("whats-new-version"));
        QVERIFY(dialog.findChild<QWidget*>(QStringLiteral("whatsNewList")));
        QVERIFY(dialog.findChild<QWidget*>(QStringLiteral("whatsNewTimeline")));
        QVERIFY(dialog.findChild<QLabel*>(QStringLiteral("badge-new")));
        QVERIFY(dialog.findChild<QLabel*>(QStringLiteral("releaseBadge")));
        const int all = dialog.visibleEntryCount();
        QVERIFY(all > 0 && dialog.dayCount() > 0);
        QCOMPARE(dialog.currentDay(), 0);
        dialog.setFilter(QStringLiteral("no such change at all"), QString());
        QCOMPARE(dialog.visibleEntryCount(), 0);
        QVERIFY(dialog.findChild<QLabel*>(QStringLiteral("whatsNewEmpty")));
        dialog.setFilter(QString(), QStringLiteral("fixed"));
        QVERIFY(dialog.visibleEntryCount() > 0 && dialog.visibleEntryCount() < all);
        QVERIFY(dialog.findChild<QPushButton*>(QStringLiteral("filter-fixed"))->isChecked());
        QVERIFY(!dialog.findChild<QPushButton*>(QStringLiteral("filter-all"))->isChecked());
        QVERIFY(!dialog.findChild<QLabel*>(QStringLiteral("badge-new")));
        dialog.setFilter(QString(), QString());
        QCOMPARE(dialog.visibleEntryCount(), all);
        QTest::qWait(20);
        if (dialog.dayCount() > 1) { // click in the timeline: the list jumps to that day
            dialog.showDay(1);
            QCOMPARE(dialog.currentDay(), 1);
            QVERIFY(dialog.findChild<QLabel*>(QStringLiteral("whatsNewStickyDay"))->isVisible() ||
                    dialog.findChild<QScrollArea*>(QStringLiteral("whatsNewList"))->verticalScrollBar()->value() > 0);
            dialog.showDay(0);
            QCOMPARE(dialog.currentDay(), 0);
        }
        // Badges by kind: new green, improved yellow, fixed blue, removed red; readable in both themes
        for (bool dark : {false, true}) {
            const QColor fresh = kindBadgeColors(QStringLiteral("new"), dark).text;
            const QColor improved = kindBadgeColors(QStringLiteral("improved"), dark).text;
            const QColor fixed = kindBadgeColors(QStringLiteral("fixed"), dark).text;
            const QColor removed = kindBadgeColors(QStringLiteral("removed"), dark).text;
            QVERIFY(fresh.hue() > 100 && fresh.hue() < 160);
            QVERIFY(improved.hue() > 35 && improved.hue() < 60);
            QVERIFY(fixed.hue() > 200 && fixed.hue() < 230);
            QVERIFY(removed.hue() < 10 || removed.hue() > 340);
            QVERIFY(dark ? fixed.lightness() > 150 : fixed.lightness() < 110);
        }
        const QString dir = qEnvironmentVariable("ZEN_SCREENSHOT_DIR");
        if (!dir.isEmpty()) {
            dialog.grab().save(dir + QStringLiteral("/dialog-whats-new.png"));
            Theme::apply(ThemeKind::Dark);
            WhatsNewDialog darkDialog(nullptr);
            darkDialog.show();
            QVERIFY(QTest::qWaitForWindowExposed(&darkDialog));
            QTest::qWait(20);
            darkDialog.grab().save(dir + QStringLiteral("/dialog-whats-new-dark.png"));
            darkDialog.showDay(1);
            darkDialog.findChild<QScrollArea*>(QStringLiteral("whatsNewList"))->verticalScrollBar()->setValue(
                darkDialog.findChild<QScrollArea*>(QStringLiteral("whatsNewList"))->verticalScrollBar()->value() + 60);
            QTest::qWait(20);
            darkDialog.grab().save(dir + QStringLiteral("/dialog-whats-new-dark-scrolled.png"));
            darkDialog.setFilter(QStringLiteral("nightly"), QStringLiteral("fixed"));
            darkDialog.grab().save(dir + QStringLiteral("/dialog-whats-new-dark-filtered.png"));
            Theme::apply(ThemeKind::Light);
        }
        MainWindow w({false});
        QVERIFY(w.actions().action(QStringLiteral("HELP-NEWS")));
    }

    void crashReportDialog() {
        // SHELL-16: a crash file that no report process took is offered at the next start.
        QTemporaryDir dir;
        qputenv("ZEN_CRASH_DIR", dir.path().toUtf8());
        const QString home = QDir::homePath();
        QFile file(dir.filePath(QStringLiteral("crash-1-2.txt")));
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write(QStringLiteral("program: Zenolith\nversion: 1.2.3\nbuild-id: abc\nerror: SIGSEGV (segmentation fault)\n"
                                  "address: 0x0\n\n[stack]\n%1/Apps/zenolith(+0x10)[0x1]\n"
                                  "/usr/lib/libQt6Core.so.6(+0x20)[0x2]\n\n[actions]\n10:00:00 FILE-02 Open\n"
                                  "10:00:01 history 1/1 Gaussian Blur (800x600, 2 layers)\n\n[log]\n"
                                  "10:00:00 warning: cannot read %1/Pictures/secret.png\n")
                       .arg(home)
                       .toUtf8());
        file.close();
        QString shown;
        QString title;
        QTimer::singleShot(200, this, [&] {
            auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
            if (!dialog) {
                return;
            }
            title = dialog->windowTitle();
            if (auto* details = dialog->findChild<QPlainTextEdit*>(QStringLiteral("crashReportDetails"))) {
                shown = details->toPlainText();
            }
            const QString shots = qEnvironmentVariable("ZEN_SHOT_DIR");
            if (!shots.isEmpty()) {
                dialog->grab().save(shots + QStringLiteral("/crash-dialog.png"));
                for (auto* button : dialog->findChildren<QPushButton*>()) {
                    button->setChecked(button->isCheckable()); // show the contents
                }
                QApplication::processEvents();
                dialog->grab().save(shots + QStringLiteral("/crash-dialog-details.png"));
            }
            dialog->reject();
        });
        crash::offerPendingReports(nullptr);
        qunsetenv("ZEN_CRASH_DIR");
        QVERIFY2(!shown.isEmpty(), "no crash report dialog");
        QVERIFY(title.contains(QStringLiteral("closed unexpectedly")));
        QVERIFY(shown.contains(QStringLiteral("SIGSEGV")));
        QVERIFY(shown.contains(QStringLiteral("~/Apps/zenolith")));
        QVERIFY(shown.contains(QStringLiteral("cannot read <path>")));
        QVERIFY2(!shown.contains(QStringLiteral("secret.png")), "file names must not reach a public issue");
        QVERIFY(!shown.contains(home + u'/'));
        if (QDir::currentPath().startsWith(home)) {
            QVERIFY2(shown.contains(QStringLiteral("Current directory\t<path>")), "the start folder can name private folders");
        }
        QCOMPARE(QDir(dir.path()).entryList({QStringLiteral("zenolith-crash-*.zip")}).size(), 1);
        QCOMPARE(QDir(dir.path()).entryList({QStringLiteral("crash-*")}).size(), 0);

        // The prefilled issue stays short enough for a browser address; the stack trace is cut.
        crash::Report report;
        report.error = QStringLiteral("SIGSEGV (segmentation fault)");
        report.version = QStringLiteral("1.2.3");
        report.reportText = QStringLiteral("version: 1.2.3\nerror: SIGSEGV (segmentation fault)\n\n[stack]\n") +
                            QStringLiteral("/usr/lib/libQt6Widgets.so.6(_ZN7QWidget5eventEP6QEvent+0x1c6)[0x7b98db376576]\n")
                                .repeated(200);
        report.systemText = QStringLiteral("[System]\nKernel\tlinux\n");
        const QUrl url(crash::issueUrl(report));
        QVERIFY(url.toEncoded().size() < 7500);
        const QUrlQuery query(url);
        QCOMPARE(query.queryItemValue(QStringLiteral("template")), QStringLiteral("crash.yml"));
        QCOMPARE(query.queryItemValue(QStringLiteral("title"), QUrl::FullyDecoded),
                 QStringLiteral("Crash: SIGSEGV (segmentation fault) in 1.2.3"));
        QVERIFY(query.queryItemValue(QStringLiteral("report"), QUrl::FullyDecoded).contains(QStringLiteral("full stack trace in the zip")));
        QVERIFY(query.queryItemValue(QStringLiteral("diagnostics"), QUrl::FullyDecoded).contains(QStringLiteral("[System]")));
    }

    void crashRecoveryStaleLock() {
        // Real crash: the lock file stays behind, its process no longer runs.
        QTemporaryDir dir;
        const auto registry = io::FileTypeRegistry::createDefault();
        auto source = core::Document::createBlank({8, 8}, core::ColorBgra::fromRgba(1, 2, 3));
        QProcess gone;
        gone.start(QStringLiteral("true"), {});
        QVERIFY(gone.waitForStarted());
        const qint64 deadPid = gone.processId();
        QVERIFY(gone.waitForFinished());
        {
            RecoveryStore live(dir.path());
            QVERIFY(live.save(1, *source, *registry.byId("pdn"), {}, QStringLiteral("pdn"), QStringLiteral("Untitled")));
            const QDir d(dir.path());
            const QString session = d.entryList({QStringLiteral("*.lock")}).value(0).chopped(5);
            QFile lock(d.filePath(session + QStringLiteral(".lock")));
            QVERIFY(lock.open(QIODevice::ReadOnly));
            QByteArray content = lock.readAll();
            content = QByteArray::number(deadPid) + content.mid(content.indexOf('\n'));
            const QString fake = QStringLiteral("%1-1").arg(deadPid);
            QFile stale(d.filePath(fake + QStringLiteral(".lock")));
            QVERIFY(stale.open(QIODevice::WriteOnly));
            stale.write(content);
            stale.close();
            QVERIFY(QFile::copy(d.filePath(session + QStringLiteral("-1.pdn")), d.filePath(fake + QStringLiteral("-1.pdn"))));
            QVERIFY(QFile::copy(d.filePath(session + QStringLiteral("-1.ini")), d.filePath(fake + QStringLiteral("-1.ini"))));
            live.finish();
        }
        RecoveryStore next(dir.path());
        const QList<RecoveryEntry> orphans = next.orphans();
        QCOMPARE(orphans.size(), 1);
        QCOMPARE(orphans[0].name, QStringLiteral("Untitled"));
        QVERIFY(orphans[0].originalPath.isEmpty());
        QVERIFY2(!QFileInfo::exists(dir.filePath(QStringLiteral("%1-1.lock").arg(deadPid))), "orphaned lock cleaned up");
    }

    void openFileUpdatesWindow() {
        QTemporaryDir dir;
        const auto registry = io::FileTypeRegistry::createDefault();
        auto source = core::Document::createBlank({123, 45}, core::ColorBgra::fromRgba(10, 200, 30));
        const QString path = dir.filePath(QStringLiteral("sample.png"));
        io::writeFileAtomic(path.toStdString(), registry.byId("png")->save(*source, {}));

        MainWindow w({false});
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        QVERIFY(w.openFile(path));
        QCOMPARE(w.document()->size(), (core::Size{123, 45}));
        QCOMPARE(w.documentName(), QStringLiteral("sample.png"));
        QVERIFY(w.windowTitle().startsWith(QStringLiteral("sample.png — ")));
        QVERIFY(!w.document()->isModified());
    }

    void paintingThroughCanvas() {
        MainWindow w({true});
        w.resize(1280, 800);
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        QTest::qWait(50);
        QTest::keyClick(w.canvas(), Qt::Key_B);
        QCOMPARE(w.currentToolId(), QStringLiteral("paintbrush"));
        auto* width = w.findChild<OptionSpin*>(QStringLiteral("optionBrushWidth"));
        QVERIFY(width);
        width->setValue(24);
        QCOMPARE(w.canvas()->settings().brushWidth, 24);
        QVERIFY(w.findChild<OptionSlider*>(QStringLiteral("optionHardness")));

        // Primary color via the Colors panel, then drag the mouse across the image.
        auto* colors = w.findChild<ColorsPanel*>();
        colors->setColors(QColor(0x4F, 0x6B, 0xED), Qt::white);
        QCOMPARE(w.canvas()->primaryColor(), core::ColorBgra::fromRgba(0x4F, 0x6B, 0xED));
        QWidget* vp = w.canvas()->viewport();
        const QPoint a = w.canvas()->docToView({200, 300}).toPoint();
        const QPoint b = w.canvas()->docToView({600, 300}).toPoint();
        QTest::mousePress(vp, Qt::LeftButton, {}, a);
        for (int i = 1; i <= 10; ++i) {
            QMouseEvent move(QEvent::MouseMove, a + (b - a) * i / 10, vp->mapToGlobal(a + (b - a) * i / 10),
                             Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
            QApplication::sendEvent(vp, &move);
        }
        QTest::mouseRelease(vp, Qt::LeftButton, {}, b);
        QCOMPARE(w.document()->layer(0).surface.pixel(400, 300), core::ColorBgra::fromRgba(0x4F, 0x6B, 0xED));
        QCOMPARE(w.document()->history().count(), 1);
        QVERIFY(w.actions().action(QStringLiteral("EDIT-01"))->isEnabled());

        // X swaps the colors, the color picker picks up the painted color again.
        QTest::keyClick(w.canvas(), Qt::Key_X);
        QCOMPARE(w.canvas()->primaryColor(), core::ColorBgra::white());
        QTest::keyClick(w.canvas(), Qt::Key_K);
        QTest::mouseClick(vp, Qt::LeftButton, {}, w.canvas()->docToView({400.5, 300.5}).toPoint());
        QCOMPARE(colors->primaryColor(), QColor(0x4F, 0x6B, 0xED));
        QTest::keyClick(w.canvas(), Qt::Key_B);
        QTest::qWait(50);
        QVERIFY(w.findChild<OptionSpin*>(QStringLiteral("optionBrushWidth"))->isVisible());
        maybeSaveShot(w, QStringLiteral("painting"));
        w.document()->history().setClean();
    }

    void selectionThroughCanvas() {
        MainWindow w({true});
        w.resize(1280, 800);
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        QTest::qWait(50);
        auto& actions = w.actions();
        QVERIFY(actions.action(QStringLiteral("EDIT-11"))->isEnabled());
        QVERIFY(!actions.action(QStringLiteral("EDIT-12"))->isEnabled()); // nothing selected
        QVERIFY(!actions.action(QStringLiteral("IMG-01"))->isEnabled());

        QTest::keyClick(w.canvas(), Qt::Key_S);
        QCOMPARE(w.currentToolId(), QStringLiteral("rectangle-select"));
        QVERIFY(w.findChild<Chip*>()); // selection mode in the options bar
        QWidget* vp = w.canvas()->viewport();
        const QPoint a = w.canvas()->docToView({150, 120}).toPoint();
        const QPoint b = w.canvas()->docToView({450, 380}).toPoint();
        QTest::mousePress(vp, Qt::LeftButton, {}, a);
        QMouseEvent move(QEvent::MouseMove, b, vp->mapToGlobal(b), Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(vp, &move);
        QTest::mouseRelease(vp, Qt::LeftButton, {}, b);
        const core::Rect sel = w.document()->selection().bounds();
        QVERIFY(std::abs(sel.width - 300) <= 2 && std::abs(sel.height - 260) <= 2);
        QVERIFY(actions.action(QStringLiteral("EDIT-13"))->isEnabled());

        // Del erases the selected pixels, Backspace fills with the primary color.
        QTest::keyClick(w.canvas(), Qt::Key_Delete);
        QCOMPARE(int(w.document()->layer(0).surface.pixel(300, 250).a), 0);
        QCOMPARE(w.document()->layer(0).surface.pixel(100, 100), core::ColorBgra::white());
        QTest::keyClick(w.canvas(), Qt::Key_I, Qt::ControlModifier); // invert
        QVERIFY(w.document()->selection().contains(10, 10));
        QTest::keyClick(w.canvas(), Qt::Key_Z, Qt::ControlModifier);
        QVERIFY(!w.document()->selection().contains(10, 10));

        // Add an ellipse (Ctrl) for a more interesting image
        QTest::keyClick(w.canvas(), Qt::Key_S); // on to the next selection tool with S
        QTest::keyClick(w.canvas(), Qt::Key_S);
        QCOMPARE(w.currentToolId(), QStringLiteral("ellipse-select"));
        const QPoint c = w.canvas()->docToView({380, 300}).toPoint();
        const QPoint d = w.canvas()->docToView({650, 520}).toPoint();
        QTest::mousePress(vp, Qt::LeftButton, Qt::ControlModifier, c);
        QMouseEvent move2(QEvent::MouseMove, d, vp->mapToGlobal(d), Qt::NoButton, Qt::LeftButton, Qt::ControlModifier);
        QApplication::sendEvent(vp, &move2);
        QTest::mouseRelease(vp, Qt::LeftButton, Qt::ControlModifier, d);
        QVERIFY(w.document()->selection().contains(200, 200) && w.document()->selection().contains(515, 410));
        QTest::qWait(150);
        maybeSaveShot(w, QStringLiteral("selection"));

        // Cropping changes the image size; undo restores it.
        actions.action(QStringLiteral("IMG-01"))->trigger();
        QCOMPARE(w.document()->size().width, w.document()->selection().bounds().width);
        QVERIFY(w.document()->size().width < 800);
        QTest::keyClick(w.canvas(), Qt::Key_Z, Qt::ControlModifier);
        QCOMPARE(w.document()->size(), (core::Size{800, 600}));
        QTest::keyClick(w.canvas(), Qt::Key_D, Qt::ControlModifier);
        QVERIFY(w.document()->selection().isEmpty());
        w.document()->history().setClean();
    }

    // --- Dialogs ------------------------------------------------------------------------------

    void panelsAsSeparateWindows() {
        MainWindow w({true});
        w.resize(1280, 800);
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        QTest::qWait(50);
        auto* colors = w.findChild<ColorsPanel*>();
        QVERIFY(!colors->isWindow()); // default: docked
        // When docked, the panel follows resizing (bottom-left corner)
        auto* workspace = w.findChild<render::CanvasView*>()->parentWidget();
        const int gap = workspace->height() - colors->geometry().bottom();
        w.resize(1180, 700);
        QTest::qWait(20);
        QCOMPARE(workspace->height() - colors->geometry().bottom(), gap);
        // … and cannot be moved while docked
        const QPoint docked = colors->pos();
        QTest::mousePress(colors, Qt::LeftButton, {}, QPoint(40, 10));
        QTest::mouseMove(colors, QPoint(140, 60));
        QTest::mouseRelease(colors, Qt::LeftButton, {}, QPoint(140, 60));
        QCOMPARE(colors->pos(), docked);
        const QPoint globalBefore = colors->mapToGlobal(QPoint(0, 0));

        auto* pin = colors->findChild<QAbstractButton*>(QStringLiteral("panelPin"));
        QVERIFY(pin && !pin->isChecked());
        pin->click();
        QVERIFY(colors->isDetached() && colors->isWindow() && colors->isVisible());
        QCOMPARE(colors->pos(), globalBefore); // appears at the same spot
        QVERIFY(colors->windowFlags().testFlag(Qt::Tool));

        // Movable beyond the main window's border
        colors->move(w.geometry().right() + 40, w.geometry().top());
        QVERIFY(!w.geometry().contains(colors->geometry().topLeft()));
        // … and moves along with the main window
        const QPoint offset = colors->pos() - w.pos();
        w.move(w.pos() + QPoint(30, 20));
        QTest::qWait(20);
        QCOMPARE(colors->pos() - w.pos(), offset);

        // Tool shortcuts also work while the floating panel is active
        QApplication::setActiveWindow(colors);
        QTest::keyClick(colors, Qt::Key_B);
        QCOMPARE(w.currentToolId(), QStringLiteral("paintbrush"));

        // Expanding: at the bottom of the screen the panel grows upward, at the top downward
        const QRect area = colors->screen()->availableGeometry();
        colors->move(area.left() + 20, area.bottom() - colors->height() - 20);
        const int bottom = colors->geometry().bottom();
        colors->setExpanded(true);
        QCOMPARE(colors->geometry().bottom(), bottom);
        colors->setExpanded(false);
        colors->move(area.left() + 20, area.top() + 20);
        colors->setExpanded(true);
        QCOMPARE(colors->geometry().top(), area.top() + 20);
        colors->setExpanded(false);

        QCOMPARE(QSettings().value(QStringLiteral("panels/WIN-COLORS/detached")).toBool(), true);
        pin->click(); // the pin docks it again: docked at the fixed spot
        QVERIFY(!colors->isWindow() && colors->isVisible());
        QCOMPARE(colors->pos(), docked);
        QCOMPARE(QSettings().value(QStringLiteral("panels/WIN-COLORS/detached")).toBool(), false);

        // Hiding and showing again (F8) docks a floating panel
        pin->click();
        QVERIFY(colors->isWindow());
        w.actions().action(QStringLiteral("WIN-COLORS"))->trigger();
        QVERIFY(!colors->isVisible());
        w.actions().action(QStringLiteral("WIN-COLORS"))->trigger();
        QVERIFY(colors->isVisible() && !colors->isWindow());
        QCOMPARE(colors->pos(), docked);

        // "Reset Panel Positions": all shown and docked
        auto* layers = w.findChild<LayersPanel*>();
        layers->findChild<QAbstractButton*>(QStringLiteral("panelPin"))->click();
        w.actions().action(QStringLiteral("WIN-HIST"))->trigger(); // hide
        w.actions().action(QStringLiteral("WIN-RESET"))->trigger();
        for (const char* id : {"WIN-TOOLS", "WIN-HIST", "WIN-LAYERS", "WIN-COLORS"}) {
            QVERIFY(w.actions().action(QString::fromLatin1(id))->isChecked());
        }
        QVERIFY(!layers->isWindow() && layers->isVisible());
        QVERIFY(w.findChild<HistoryPanel*>()->isVisible());
        QVERIFY(w.findChild<QAbstractButton*>(QStringLiteral("resetPanels")));
    }

    void multipleImages() {
        MainWindow w({true});
        w.resize(1280, 800);
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        core::Document* first = w.document();
        w.newDocument({300, 200});
        w.newDocument({64, 64});
        QCOMPARE(w.imageCount(), 3);
        QCOMPARE(w.currentImageIndex(), 2);
        QCOMPARE(w.document()->size(), (core::Size{64, 64}));
        auto* tabs = w.findChild<ImageTabBar*>();
        QVERIFY(tabs);
        QCOMPARE(tabs->count(), 3);
        QVERIFY(tabs->tab(2)->isSelected() && !tabs->tab(0)->isSelected());
        // Remember the zoom per image
        w.canvas()->setScaleCentered(4.0);
        QTest::keyClick(w.canvas(), Qt::Key_Tab, Qt::ControlModifier);
        QCOMPARE(w.document(), first);
        QTest::keyClick(w.canvas(), Qt::Key_Backtab, Qt::ControlModifier | Qt::ShiftModifier);
        QCOMPARE(w.currentImageIndex(), 2);
        QCOMPARE(w.canvas()->scale(), 4.0);
        // Clicking a tab switches
        QTest::mouseClick(tabs->tab(1), Qt::LeftButton, {}, QPoint(30, 30));
        QCOMPARE(w.document()->size(), (core::Size{300, 200}));
        maybeSaveShot(w, QStringLiteral("mainwindow-tabs"));
        // Closing switches to the neighbor
        w.actions().action(QStringLiteral("FILE-09"))->trigger();
        QCOMPARE(w.imageCount(), 2);
        QCOMPARE(w.document()->size(), (core::Size{64, 64}));
        w.actions().action(QStringLiteral("FILE-10"))->trigger();
        QCOMPARE(w.imageCount(), 0);
        QVERIFY(!w.document());
        QVERIFY(!tabs->isVisible());
        QVERIFY(!w.actions().action(QStringLiteral("IMG-03"))->isEnabled());
    }

    void clipboardRoundTrip() {
        MainWindow w({true});
        w.resize(1280, 800);
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        core::Document* doc = w.document();
        const auto red = core::ColorBgra::fromRgba(255, 0, 0);
        doc->setSelection(core::Selection::fromRect({10, 20, 30, 40}));
        core::fillSelection(*doc, red);
        w.actions().action(QStringLiteral("EDIT-04"))->trigger();
        const QImage clip = QApplication::clipboard()->image();
        QCOMPARE(clip.size(), QSize(30, 40));
        QCOMPARE(QColor(clip.pixel(5, 5)), QColor(255, 0, 0));
        QVERIFY(w.actions().action(QStringLiteral("EDIT-07"))->isEnabled());

        // Cut: one history step, pixels transparent
        const int before = doc->history().count();
        w.actions().action(QStringLiteral("EDIT-03"))->trigger();
        QCOMPARE(doc->history().count(), before + 1);
        QCOMPARE(int(doc->layer(0).surface.pixel(15, 25).a), 0);

        // Paste: floating with "Move Selected Pixels", the layer below stays
        core::deselect(*doc);
        w.actions().action(QStringLiteral("EDIT-07"))->trigger();
        QCOMPARE(w.currentToolId(), QStringLiteral("move-pixels"));
        QCOMPARE(doc->history().item(doc->history().position() - 1).name(), std::string("Paste"));
        QCOMPARE(doc->selection().bounds(), (core::Rect{0, 0, 30, 40}));
        QCOMPARE(doc->layer(0).surface.pixel(5, 5), red);
        // Dragging moves the pasted pixels; the old spot is white again (not transparent).
        auto* vp = w.canvas()->viewport();
        const QPointF o = w.canvas()->docToView({5.5, 5.5});
        const QPoint start = o.toPoint();
        QTest::mousePress(vp, Qt::LeftButton, {}, start);
        QMouseEvent move(QEvent::MouseMove, QPointF(start + QPoint(100, 0)), vp->mapToGlobal(QPointF(start + QPoint(100, 0))),
                         Qt::NoButton, Qt::LeftButton, {});
        QApplication::sendEvent(vp, &move);
        QTest::mouseRelease(vp, Qt::LeftButton, {}, start + QPoint(100, 0));
        const double s = w.canvas()->scale();
        const int dx = int(std::lround(100 / s));
        QCOMPARE(doc->layer(0).surface.pixel(5, 5), core::ColorBgra::white());
        QCOMPARE(doc->layer(0).surface.pixel(5 + dx, 5), red);

        // Paste into new image
        w.actions().action(QStringLiteral("EDIT-09"))->trigger();
        QCOMPARE(w.imageCount(), 2);
        QCOMPARE(w.document()->size(), (core::Size{30, 40}));
        QVERIFY(!w.document()->isModified());

        // Copy / paste selection
        w.setCurrentImage(0);
        doc->setSelection(core::Selection::fromEllipse(100, 100, 150, 140));
        w.actions().action(QStringLiteral("EDIT-06"))->trigger();
        core::deselect(*doc);
        w.actions().action(QStringLiteral("EDIT-10-REPLACE"))->trigger();
        QCOMPARE(doc->selection(), core::Selection::fromEllipse(100, 100, 150, 140));
        doc->history().setClean();
        w.closeDocument();
        w.document()->history().setClean();
    }

    void imageAndLayerMenus() {
        MainWindow w({true});
        w.resize(1280, 800);
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        core::Document* doc = w.document();
        auto trigger = [&](const char* id) {
            QAction* a = w.actions().action(QString::fromLatin1(id));
            QVERIFY2(a->isEnabled(), id);
            a->trigger();
        };
        trigger("IMG-07"); // 90° clockwise
        QCOMPARE(doc->size(), (core::Size{600, 800}));
        trigger("IMG-08");
        QCOMPARE(doc->size(), (core::Size{800, 600}));
        QVERIFY(!w.actions().action(QStringLiteral("LAY-02"))->isEnabled()); // last layer
        trigger("LAY-01");
        QCOMPARE(doc->layerCount(), 2);
        QCOMPARE(doc->activeLayerIndex(), 1);
        QCOMPARE(doc->layer(1).name, std::string("Layer 2"));
        trigger("LAY-03");
        QCOMPARE(doc->layerCount(), 3);
        trigger("LAY-11"); // down
        QCOMPARE(doc->activeLayerIndex(), 1);
        trigger("LAY-04");
        QCOMPARE(doc->layerCount(), 2);
        trigger("LAY-02");
        QCOMPARE(doc->layerCount(), 1);

        // Layers panel: a click selects, the eye toggles visibility (with a history entry)
        trigger("LAY-01");
        auto* panel = w.findChild<LayersPanel*>();
        QVERIFY(panel);
        auto* list = panel->findChild<QWidget*>(QStringLiteral("layerList"));
        QVERIFY(list);
        // row 0 = top layer (index 1), row 1 = background
        QTest::mouseClick(list, Qt::LeftButton, {}, QPoint(60, 48 + 24));
        QCOMPARE(doc->activeLayerIndex(), 0);
        const int history = doc->history().count();
        QTest::mouseClick(list, Qt::LeftButton, {}, QPoint(list->width() - 24, 24));
        QVERIFY(!doc->layer(1).visible);
        QCOMPARE(doc->history().count(), history + 1);
        QCOMPARE(doc->history().item(doc->history().position() - 1).name(), std::string("Layer Visibility"));
        maybeSaveShot(w, QStringLiteral("mainwindow-layers"));
        // Fixed height: three layers plus buttons, no row behind the buttons, scrolling from four layers
        auto* scroll = panel->findChild<QScrollArea*>();
        QVERIFY(scroll);
        const QSize twoLayers = panel->size();
        QCOMPARE(scroll->height(), LayersPanel::kVisibleLayers * 52);
        for (int i = 0; i < 3; ++i) {
            trigger("LAY-01");
        }
        QCOMPARE(doc->layerCount(), 5);
        QCOMPARE(panel->size(), twoLayers);
        QCoreApplication::processEvents();
        QVERIFY(scroll->verticalScrollBar()->maximum() > 0);
        // Toggling a layer further down keeps the scroll position (the active layer is at the top)
        trigger("LAY-14"); // Go to Top Layer
        QCOMPARE(doc->activeLayerIndex(), 4);
        QCoreApplication::processEvents();
        QScrollBar* bar = scroll->verticalScrollBar();
        bar->setValue(bar->maximum());
        QTest::mouseClick(list, Qt::LeftButton, {}, QPoint(list->width() - 24, 4 * 52 + 24));
        QCoreApplication::processEvents();
        QVERIFY(!doc->layer(0).visible);
        QCOMPARE(bar->value(), bar->maximum());
        // The hovered row follows a resting mouse while the list scrolls
        bar->setValue(0);
        QCoreApplication::processEvents();
        QCursor::setPos(scroll->viewport()->mapToGlobal(QPoint(60, 52 + 24)));
        if (scroll->viewport()->mapFromGlobal(QCursor::pos()) == QPoint(60, 52 + 24)) { // cursor can be placed
            bar->setValue(52);
            QCoreApplication::processEvents();
            QCOMPARE(list->property("hoveredLayer").toInt(), doc->layerCount() - 1 - 2);
            bar->setValue(0);
            QCoreApplication::processEvents();
            QCOMPARE(list->property("hoveredLayer").toInt(), doc->layerCount() - 1 - 1);
            QCursor::setPos(QPoint(-100, -100));
        }
        // A newly activated layer is still brought into view
        bar->setValue(0);
        trigger("LAY-17"); // Go to Bottom Layer
        QCOMPARE(doc->activeLayerIndex(), 0);
        QCoreApplication::processEvents();
        QCOMPARE(bar->value(), bar->maximum());
        trigger("LAY-14"); // Go to Top Layer
        QCOMPARE(doc->activeLayerIndex(), 4);
        QCoreApplication::processEvents();
        QCOMPARE(bar->value(), 0);
        for (auto* button : panel->findChildren<IconButton*>()) {
            const QPoint top = button->mapTo(panel, QPoint(0, 0));
            if (button->isVisible() && top.y() > scroll->geometry().top()) { // layer buttons, not the title bar
                QVERIFY2(top.y() >= scroll->geometry().bottom(), "button overlaps the layer list");
                QVERIFY(top.y() + button->height() <= panel->height());
            }
        }
        doc->history().setClean();
    }

    void rulersAndUnits() {
        MainWindow w({true});
        w.resize(1280, 800);
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        auto* top = w.findChild<Ruler*>(QStringLiteral("rulerTop"));
        auto* left = w.findChild<Ruler*>(QStringLiteral("rulerLeft"));
        QVERIFY(top && left);
        QVERIFY(!top->isVisible());
        const int canvasX = w.canvas()->x();
        auto* toolsPanel = w.findChild<ToolsPanel*>();
        auto* historyPanel = w.findChild<HistoryPanel*>();
        QVERIFY(toolsPanel && historyPanel);
        const QPoint toolsBefore = toolsPanel->pos();
        const QPoint historyBefore = historyPanel->pos();
        w.actions().action(QStringLiteral("VIEW-07"))->trigger();
        QVERIFY(top->isVisible() && left->isVisible());
        QCOMPARE(w.canvas()->x(), canvasX + Ruler::kThickness);
        // Panels keep the same distance to the rulers as to the window edge
        QCOMPARE(toolsPanel->pos(), toolsBefore + QPoint(Ruler::kThickness, 1 + Ruler::kThickness));
        QCOMPARE(toolsPanel->x(), left->geometry().right() + 1 + toolsBefore.x());
        QCOMPARE(historyPanel->pos(), historyBefore + QPoint(0, 1 + Ruler::kThickness)); // right edge: no ruler
        w.actions().action(QStringLiteral("VIEW-07"))->trigger();
        QCOMPARE(toolsPanel->pos(), toolsBefore);
        w.actions().action(QStringLiteral("VIEW-07"))->trigger();
        QCOMPARE(top->x(), w.canvas()->x());
        QCOMPARE(QSettings().value(QStringLiteral("view/rulers")).toBool(), true);

        w.document()->setSelection(core::Selection::fromRect({0, 0, 192, 96}));
        auto* status = w.findChild<StatusBar*>();
        w.actions().action(QStringLiteral("VIEW-08-IN"))->trigger();
        QVERIFY(w.actions().action(QStringLiteral("VIEW-08-IN"))->isChecked());
        QVERIFY(!w.actions().action(QStringLiteral("VIEW-08-PX"))->isChecked());
        bool found = false;
        for (QLabel* label : status->findChildren<QLabel*>()) {
            found = found || label->text() == QStringLiteral("2,00 × 1,00");
        }
        QVERIFY(found);
        QCOMPARE(formatMeasure(96, MeasurementUnit::Centimeter, 96), QStringLiteral("2,54"));
        maybeSaveShot(w, QStringLiteral("mainwindow-rulers"));
        w.actions().action(QStringLiteral("VIEW-08-PX"))->trigger();
        w.actions().action(QStringLiteral("VIEW-07"))->trigger();
        QVERIFY(!top->isVisible());
        w.document()->history().setClean();
    }

    void rotateZoomDialog() {
        auto doc = core::Document::createBlank({60, 40});
        RotateZoomDialog dialog(*doc, nullptr);
        auto* angle = dialog.findChild<QDoubleSpinBox*>(QStringLiteral("angle"));
        auto* zoom = dialog.findChild<QDoubleSpinBox*>(QStringLiteral("zoom"));
        auto* quality = dialog.findChild<QDoubleSpinBox*>(QStringLiteral("quality"));
        QVERIFY(angle && zoom && quality);
        QCOMPARE(angle->minimum(), -180.0);
        QCOMPARE(zoom->maximum(), 16.0);
        QCOMPARE(quality->value(), 2.0);
        QCOMPARE(dialog.findChild<QComboBox*>(QStringLiteral("tiling"))->count(), 3);
        angle->setValue(45);
        QTRY_VERIFY(doc->layer(0).surface.pixel(0, 0).a < 64); // live preview
        maybeSaveShot(dialog, QStringLiteral("dialog-rotate-zoom"));
        dialog.reject();
        QCOMPARE(doc->layer(0).surface.pixel(0, 0), core::ColorBgra::white());
        QCOMPARE(doc->history().count(), 0);

        RotateZoomDialog second(*doc, nullptr);
        core::RotateZoom p;
        p.zoom = 0.5;
        p.tiling = core::RotateZoom::Tiling::Repeat;
        second.setParams(p);
        second.accept();
        QVERIFY(second.commit());
        QCOMPARE(doc->history().count(), 1);
        QCOMPARE(doc->layer(0).surface.pixel(0, 0), core::ColorBgra::white());
    }

    void unsavedImagesDialog() {
        MainWindow w({true});
        w.resize(1280, 800);
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        // three images, two of them modified
        core::Document* first = w.document();
        first->setSelection(core::Selection::fromRect({0, 0, 10, 10}));
        core::eraseSelection(*first, "Erase Selection", "delete");
        w.newDocument({64, 48});
        w.newDocument({32, 32});
        w.document()->setSelection(core::Selection::fromRect({0, 0, 8, 8}));
        core::fillSelection(*w.document(), core::ColorBgra::black());
        QCOMPARE(w.imageCount(), 3);

        int seen = 0;
        auto drive = [&](const QString& button, bool clickThumb) {
            QTimer::singleShot(0, [&, button, clickThumb] {
                QWidget* dialog = nullptr;
                QTRY_VERIFY((dialog = QApplication::activeModalWidget()) != nullptr);
                QCOMPARE(dialog->objectName(), QStringLiteral("unsavedImagesDialog"));
                seen = int(dialog->findChildren<QAbstractButton*>(QRegularExpression(QStringLiteral("^unsavedThumb"))).size());
                if (clickThumb) {
                    QTest::mouseClick(dialog->findChild<QAbstractButton*>(QStringLiteral("unsavedThumb0")), Qt::LeftButton);
                }
                maybeSaveShot(*dialog, QStringLiteral("dialog-unsaved-images"));
                for (QPushButton* b : dialog->findChildren<QPushButton*>()) {
                    if (b->text() == button) {
                        b->click();
                    }
                }
            });
        };
        drive(QStringLiteral("Cancel"), true);
        QVERIFY(!w.closeAll());
        QCOMPARE(seen, 2);
        QCOMPARE(w.imageCount(), 3);
        QCOMPARE(w.document(), first); // clicking the thumbnail shows the image
        drive(QStringLiteral("Don't Save"), false);
        QVERIFY(w.closeAll());
        QCOMPARE(w.imageCount(), 0);
    }

    void pasteFileFromClipboard() {
        MainWindow w({true});
        w.resize(1280, 800);
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        QTemporaryDir dir;
        const QString file = dir.filePath(QStringLiteral("copied.png"));
        QImage img(20, 10, QImage::Format_ARGB32);
        img.fill(Qt::red);
        QVERIFY(img.save(file));
        auto* mime = new QMimeData;
        mime->setUrls({QUrl::fromLocalFile(file)});
        QApplication::clipboard()->setMimeData(mime);
        QVERIFY(w.actions().action(QStringLiteral("EDIT-09"))->isEnabled());
        w.actions().action(QStringLiteral("EDIT-09"))->trigger();
        QCOMPARE(w.imageCount(), 2);
        QCOMPARE(w.document()->size(), (core::Size{20, 10}));
        QCOMPARE(w.document()->layer(0).surface.pixel(5, 5), core::ColorBgra::fromRgba(255, 0, 0));
        QApplication::clipboard()->clear();
    }

    void shapesCatalogRender() {
        // All shapes as outline + fill; with ZEN_SCREENSHOT_DIR as an image for visual inspection.
        auto doc = core::Document::createBlank({8 * 90, 4 * 90});
        for (int i = 0; i < core::kShapeKindCount; ++i) {
            const double x = (i % 8) * 90 + 10;
            const double y = (i / 8) * 90 + 10;
            const auto polys = core::shapeOutline(core::ShapeKind(i), {x, y}, {x + 70, y + 70});
            QVERIFY(!polys.empty());
            {
                core::StrokeRasterizer fill(*doc, 0, core::ColorBgra::fromRgba(150, 170, 240), core::PaintBlend::Normal);
                fill.addPolygons(polys, true);
            }
            core::StrokeRasterizer line(*doc, 0, core::ColorBgra::black(), core::PaintBlend::Normal);
            for (auto poly : polys) {
                poly.push_back(poly[0]);
                poly.push_back(poly[1]);
                core::StrokeStyle st;
                core::strokePolyline(line, poly, st);
            }
        }
        // The gear has a hole: the center stays white
        const double gx = (int(core::ShapeKind::Gear) % 8) * 90 + 45;
        const double gy = (int(core::ShapeKind::Gear) / 8) * 90 + 45;
        QCOMPARE(doc->layer(0).surface.pixel(int(gx), int(gy)), core::ColorBgra::white());
        const QString dir = qEnvironmentVariable("ZEN_SCREENSHOT_DIR");
        if (!dir.isEmpty()) {
            const auto pixels = core::flatten(*doc);
            QImage img(reinterpret_cast<const uchar*>(pixels.data()), doc->size().width, doc->size().height,
                       QImage::Format_ARGB32);
            img.copy().save(QDir(dir).filePath(QStringLiteral("shapes-catalog.png")));
        }
    }

    void saveExtensionFollowsChosenFormat() {
        // System dialogs do not swap the extension when the format changes: Zenolith adjusts it afterwards
        const QList<SaveFileFilter> f{{QStringLiteral("Paint.NET Image (*.pdn)"), {QStringLiteral("pdn")}},
                                      {QStringLiteral("JPEG (*.jpg *.jpeg)"), {QStringLiteral("jpg"), QStringLiteral("jpeg")}},
                                      {QStringLiteral("DirectDraw Surface (DDS) (*.dds)"), {QStringLiteral("dds")}}};
        QCOMPARE(adjustSaveExtension(QStringLiteral("/a/Untitled.pdn"), f, 2, 0), QStringLiteral("/a/Untitled.dds"));
        QCOMPARE(adjustSaveExtension(QStringLiteral("/a/Photo.jpeg"), f, 1, 0), QStringLiteral("/a/Photo.jpeg"));
        QCOMPARE(adjustSaveExtension(QStringLiteral("/a/Photo.JPG"), f, 1, 0), QStringLiteral("/a/Photo.JPG"));
        QCOMPARE(adjustSaveExtension(QStringLiteral("/a/v1.2"), f, 0, 0), QStringLiteral("/a/v1.2.pdn"));
        // Type not changed, but another known extension typed: that one wins
        QCOMPARE(adjustSaveExtension(QStringLiteral("/a/Image.dds"), f, 0, 0), QStringLiteral("/a/Image.dds"));
        QCOMPARE(adjustSaveExtension(QStringLiteral("/a/Image.dds"), f, 1, 0), QStringLiteral("/a/Image.jpg"));
    }

    void portalSaveFileRoundTrip() {
        // Runs only with a fake portal in its own D-Bus session (local helper script),
        // so that no real dialog opens: checks the signatures and result of the portal call.
        if (qEnvironmentVariableIsEmpty("ZENOLITH_FAKE_PORTAL")) {
            QSKIP("only with ZENOLITH_FAKE_PORTAL");
        }
        const QList<SaveFileFilter> f{{QStringLiteral("Paint.NET Image (*.pdn)"), {QStringLiteral("pdn")}},
                                      {QStringLiteral("JPEG (*.jpg *.jpeg)"), {QStringLiteral("jpg"), QStringLiteral("jpeg")}},
                                      {QStringLiteral("DirectDraw Surface (DDS) (*.dds)"), {QStringLiteral("dds")}}};
        const auto choice = portalSaveFile(nullptr, QStringLiteral("Save As"), QDir::tempPath(),
                                           QStringLiteral("Untitled.pdn"), f, 0);
        QVERIFY(choice.has_value());
        QCOMPARE(choice->path, QStringLiteral("/tmp/zz/Untitled.pdn"));
        QCOMPARE(choice->filterIndex, 2); // the fake portal picks DDS
        QCOMPARE(adjustSaveExtension(choice->path, f, choice->filterIndex, 0), QStringLiteral("/tmp/zz/Untitled.dds"));
    }

    void effectPreviewLiveWhileDragging() {
        // Slider moved every 5 ms (like dragging): the preview must already follow along,
        // not only once nothing changes anymore. Drag until three updates arrived (at most 5 s),
        // so that slow runners (sanitizers in CI) do not fail on time alone.
        auto doc = core::Document::createBlank({400, 300}, core::ColorBgra{40, 80, 200, 255});
        const effects::Effect* hs = effects::EffectRegistry::builtin().byId("hue-saturation");
        QVERIFY(hs);
        EffectDialog dlg(*hs, *doc, effects::PropertyValues::defaults(hs->schema()), {}, nullptr);
        dlg.show();
        QVERIFY(dlg.waitForPreview());
        const core::ColorBgra start = doc->layer(0).surface.pixel(10, 10);
        int updatesWhileDragging = 0;
        core::ColorBgra last = start;
        QElapsedTimer timer;
        timer.start();
        for (int step = 0; updatesWhileDragging < 3 && timer.elapsed() < 5000; ++step) {
            dlg.setNumber(QStringLiteral("hue"), -180 + (step * 7) % 360);
            QTest::qWait(5);
            const core::ColorBgra now = doc->layer(0).surface.pixel(10, 10);
            if (!(now == last)) {
                ++updatesWhileDragging;
                last = now;
            }
        }
        QVERIFY2(updatesWhileDragging >= 3, qPrintable(QString::number(updatesWhileDragging)));
        QVERIFY(dlg.waitForPreview()); // at the end the last value is shown
        dlg.reject();
        QCOMPARE(doc->layer(0).surface.pixel(10, 10), start);
    }

    void effectDialogPreviewAndCommit() {
        auto doc = core::Document::createBlank({80, 60});
        for (int y = 0; y < 60; ++y) {
            for (int x = 0; x < 40; ++x) {
                doc->layer(0).surface.setPixel(x, y, core::ColorBgra::black());
            }
        }
        const effects::Effect* blur = effects::EffectRegistry::builtin().byId("gaussian-blur");
        QVERIFY(blur);
        {
            EffectDialog dlg(*blur, *doc, effects::PropertyValues::defaults(blur->schema()), {}, nullptr);
            dlg.show();
            QVERIFY(dlg.findChild<QDoubleSpinBox*>(QStringLiteral("radius")));
            dlg.setNumber(QStringLiteral("radius"), 10);
            QVERIFY(dlg.waitForPreview());
            const int previewed = doc->layer(0).surface.pixel(40, 30).r;
            QVERIFY(previewed > 0 && previewed < 255); // preview is on the layer
            QCOMPARE(doc->history().count(), 0);
            dlg.reject();
            QCOMPARE(int(doc->layer(0).surface.pixel(40, 30).r), 255); // cancel restores
        }
        {
            EffectDialog dlg(*blur, *doc, effects::PropertyValues::defaults(blur->schema()), {}, nullptr);
            dlg.setNumber(QStringLiteral("radius"), 6);
            QVERIFY(dlg.commit());
            QCOMPARE(doc->history().count(), 1);
            QCOMPARE(QString::fromStdString(doc->history().item(0).name()), QStringLiteral("Gaussian Blur"));
            QVERIFY(doc->layer(0).surface.pixel(40, 30).r < 255);
        }
        // All dialogs can be created; with ZEN_SCREENSHOT_DIR as an image for visual inspection
        for (const auto& e : effects::EffectRegistry::builtin().all()) {
            if (!e->info().hasDialog) {
                continue;
            }
            EffectDialog dlg(*e, *doc, effects::PropertyValues::defaults(e->schema()), {}, nullptr);
            dlg.show();
            QVERIFY(QTest::qWaitForWindowExposed(&dlg));
            QVERIFY2(dlg.waitForPreview(), e->info().id.c_str());
            maybeSaveShot(dlg, QStringLiteral("fx-") + QString::fromStdString(e->info().id));
            dlg.reject();
        }
    }

    void levelsAndCurvesDialogs() {
        auto doc = core::Document::createBlank({64, 32});
        for (int y = 0; y < 32; ++y) {
            for (int x = 0; x < 64; ++x) {
                const auto v = std::uint8_t(64 + x * 2);
                doc->layer(0).surface.setPixel(x, y, {v, v, v, 255});
            }
        }
        const auto& reg = effects::EffectRegistry::builtin();
        {
            EffectDialog dlg(*reg.byId("levels"), *doc, {}, {}, nullptr);
            dlg.show();
            auto* autoButton = dlg.findChild<QPushButton*>(QStringLiteral("auto"));
            QVERIFY(autoButton);
            autoButton->click();
            QVERIFY(dlg.isVisible()); // "Auto" does not close the dialog
            QVERIFY(dlg.waitForPreview());
            QVERIFY(dlg.findChild<QSpinBox*>(QStringLiteral("inLow"))->value() > 60);
            QVERIFY(dlg.commit());
            QVERIFY(doc->layer(0).surface.pixel(0, 0).r < 10);
            QVERIFY(doc->layer(0).surface.pixel(63, 0).r > 245);
        }
        {
            EffectDialog dlg(*reg.byId("curves"), *doc, {}, {}, nullptr);
            dlg.show();
            QVERIFY(QTest::qWaitForWindowExposed(&dlg));
            auto* editor = dlg.findChild<QWidget*>(QStringLiteral("curveEditor"));
            QVERIFY(editor);
            // Click the point in the middle and drag it up → image gets brighter
            const QPoint mid(editor->width() / 2, editor->height() / 2);
            QTest::mousePress(editor, Qt::LeftButton, {}, mid);
            QMouseEvent move(QEvent::MouseMove, QPointF(mid.x(), mid.y() - 60), editor->mapToGlobal(QPointF(mid.x(), mid.y() - 60)),
                             Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
            QApplication::sendEvent(editor, &move);
            QTest::mouseRelease(editor, Qt::LeftButton, {}, QPoint(mid.x(), mid.y() - 60));
            QCOMPARE(dlg.values().list("luminosity").size(), std::size_t(6));
            const int before = doc->layer(0).surface.pixel(32, 0).r;
            QVERIFY(dlg.commit());
            QVERIFY(doc->layer(0).surface.pixel(32, 0).r > before + 20);
        }
    }

    void checkerboardFollowsPixelGrid() {
        QCOMPARE(render::CanvasView::checkerCellPixels(8.0), 1);
        QCOMPARE(render::CanvasView::checkerCellPixels(32.0), 1);
        QCOMPARE(render::CanvasView::checkerCellPixels(2.0), 4);
        QCOMPARE(render::CanvasView::checkerCellPixels(1.0), 8);
        QCOMPARE(render::CanvasView::checkerCellPixels(0.25), 32);

        auto doc = core::Document::createBlank({40, 30}, core::ColorBgra::transparent());
        render::CanvasView view;
        view.resize(500, 400);
        view.setDocument(doc.get());
        for (const double scale : {8.0, 3.0, 1.0, 0.5}) {
            view.setScaleCentered(scale);
            const QImage shot = view.viewport()->grab().toImage();
            const QRect img = view.imageViewRect();
            const int cell = render::CanvasView::checkerCellPixels(scale);
            QVERIFY(img.width() >= int(40 * scale) - 1);
            QVERIFY(shot.pixelColor(img.topLeft()) != shot.pixelColor(img.topLeft() + QPoint(int(cell * scale), 0)));
            maybeSaveShot(*view.viewport(), QStringLiteral("checker-%1").arg(scale));
            // Every image pixel shows one flat color, and the color only changes on square edges
            for (int y = 0; y < 30; ++y) {
                for (int x = 0; x < 40; ++x) {
                    const QPoint a(int(std::lround(img.left() + x * scale)), int(std::lround(img.top() + y * scale)));
                    const QPoint b(int(std::lround(img.left() + (x + 1) * scale)) - 1,
                                   int(std::lround(img.top() + (y + 1) * scale)) - 1);
                    if (b.x() < a.x() || b.y() < a.y()) {
                        continue; // pixel smaller than a screen pixel
                    }
                    QCOMPARE(shot.pixelColor(a), shot.pixelColor(b));
                    const bool dark = ((x / cell + y / cell) & 1) == 0;
                    const QColor expected = shot.pixelColor(img.topLeft());
                    QCOMPARE(shot.pixelColor(a) == expected, dark);
                }
            }
        }

        // "Green screen": one color of choice instead of the checkerboard
        render::CanvasOptions options;
        options.transparencyColor = QColor(0x00, 0xB1, 0x40);
        view.setOptions(options);
        view.setScaleCentered(8.0);
        const QImage solidShot = view.viewport()->grab().toImage();
        const QRect solidRect = view.imageViewRect();
        QCOMPARE(solidShot.pixelColor(solidRect.topLeft()), QColor(0x00, 0xB1, 0x40));
        QCOMPARE(solidShot.pixelColor(solidRect.center()), QColor(0x00, 0xB1, 0x40));

        AppSettings defaults;
        QVERIFY(!defaults.solidTransparency);
        SettingsDialog dialog(defaults, {}, nullptr);
        auto* solid = dialog.findChild<QRadioButton*>(QStringLiteral("transparencySolid"));
        auto* swatch = dialog.findChild<QWidget*>(QStringLiteral("transparencyColor"));
        auto* brightness = dialog.findChild<QWidget*>(QStringLiteral("checkerBrightness"));
        QVERIFY(solid && swatch && brightness);
        QVERIFY(!swatch->isEnabled());
        QVERIFY(brightness->isEnabled());
        solid->setChecked(true);
        QVERIFY(dialog.settings().solidTransparency);
        QVERIFY(swatch->isEnabled());
        QVERIFY(!brightness->isEnabled());
        dialog.findChild<QRadioButton*>(QStringLiteral("transparencyCheckerboard"))->setChecked(true);
        QVERIFY(!dialog.settings().solidTransparency);
    }

    void textLayoutAndTool() {
        render::CanvasView view;
        tools::TextRequest req;
        req.text = U"Ab\ncd";
        req.pixelSize = 20;
        const tools::TextLayout lay = view.layoutText(req);
        QCOMPARE(lay.carets.size(), std::size_t(6)); // A b | c d + end
        QVERIFY(lay.width > 10);
        QVERIFY(lay.lineHeight >= 20);
        QCOMPARE(lay.carets[3].x, 0.0);           // start of the second line
        QVERIFY(lay.carets[3].y > lay.carets[0].y);
        int inked = 0;
        for (auto c : lay.mask) {
            inked += c > 128 ? 1 : 0;
        }
        QVERIFY(inked > 20);

        // Tool on a real canvas: typing, line break, finishing
        auto doc = core::Document::createBlank({200, 100});
        view.setDocument(doc.get());
        const tools::ToolRegistry registry = tools::ToolRegistry::createDefault();
        tools::Tool* text = registry.byId("text");
        view.setTool(text);
        tools::PointerEvent e;
        e.docX = 20;
        e.docY = 30;
        e.button = tools::PointerButton::Left;
        text->pointerDown(view, e);
        text->pointerUp(view, e);
        QVERIFY(text->capturesKeyboard());
        core::Rect changed;
        const int listener = doc->addListener([&](const core::DocumentChange& c) { changed = changed.united(c.rect); });
        tools::KeyInput in;
        in.text = U"Hi";
        QVERIFY(text->keyInput(view, in));
        QVERIFY(!changed.isEmpty()); // otherwise the canvas does not redraw the text
        doc->removeListener(listener);
        int dark = 0;
        for (int y = 0; y < 100; ++y) {
            for (int x = 0; x < 200; ++x) {
                dark += doc->layer(0).surface.pixel(x, y).r < 128 ? 1 : 0;
            }
        }
        QVERIFY(dark > 10);
        QCOMPARE(doc->history().count(), 0); // no entry yet while typing
        // Keyboard via the canvas (letters are otherwise tool shortcuts)
        QTest::keyClicks(&view, QStringLiteral("xy"));
        QTest::keyClick(&view, Qt::Key_Return);
        QTest::keyClicks(&view, QStringLiteral("z"));
        QCOMPARE(doc->history().count(), 0);
        text->commit(view);
        QCOMPARE(doc->history().count(), 1);
        QCOMPARE(QString::fromStdString(doc->history().item(0).name()), QStringLiteral("Text"));
        QVERIFY(!text->capturesKeyboard());
        view.setTool(nullptr);
        view.setDocument(nullptr);
    }

    void layerPropertiesDialog() {
        auto doc = core::Document::createBlank({32, 32});
        LayerPropertiesDialog dialog(*doc, 0, nullptr);
        auto* name = dialog.findChild<QLineEdit*>(QStringLiteral("name"));
        auto* opacity = dialog.findChild<QSpinBox*>(QStringLiteral("opacity"));
        auto* mode = dialog.findChild<QComboBox*>(QStringLiteral("blendMode"));
        auto* visible = dialog.findChild<QCheckBox*>(QStringLiteral("visible"));
        QVERIFY(name && opacity && mode && visible);
        QCOMPARE(mode->count(), core::kBlendModeCount);
        QCOMPARE(mode->itemText(13), QStringLiteral("Xor"));
        opacity->setValue(128);
        QCOMPARE(int(doc->layer(0).opacity), 128); // live preview
        name->setText(QStringLiteral("Base"));
        mode->setCurrentIndex(1);
        maybeSaveShot(dialog, QStringLiteral("dialog-layer-properties"));
        dialog.reject();
        QCOMPARE(int(doc->layer(0).opacity), 255);
        QCOMPARE(doc->layer(0).name, std::string("Background"));

        LayerPropertiesDialog second(*doc, 0, nullptr);
        second.findChild<QSpinBox*>(QStringLiteral("opacity"))->setValue(100);
        second.findChild<QCheckBox*>(QStringLiteral("visible"))->setChecked(false);
        second.accept();
        second.commit();
        QCOMPARE(int(doc->layer(0).opacity), 100);
        QVERIFY(!doc->layer(0).visible);
        QCOMPARE(doc->history().count(), 2); // one step per property, as in the original
        QCOMPARE(doc->history().item(0).name(), std::string("Layer Opacity"));
        QCOMPARE(doc->history().item(1).name(), std::string("Layer Visibility"));
        doc->undo();
        doc->undo();
        QCOMPARE(int(doc->layer(0).opacity), 255);
    }

    void resizeAndCanvasDialogs() {
        ResizeImageDialog resize({800, 600}, 96, nullptr);
        auto* width = resize.findChild<QSpinBox*>(QStringLiteral("width"));
        auto* height = resize.findChild<QSpinBox*>(QStringLiteral("height"));
        QVERIFY(width && height);
        width->setValue(400);
        QCOMPARE(height->value(), 300);
        auto* byPercent = resize.findChild<QAbstractButton*>(QStringLiteral("byPercent"));
        QVERIFY(byPercent);
        byPercent->setChecked(true);
        resize.findChild<QDoubleSpinBox*>(QStringLiteral("percent"))->setValue(25);
        QCOMPARE(resize.imageSize(), (core::Size{200, 150}));
        QVERIFY(resize.gammaCorrect());
        QCOMPARE(resize.resamplingMode(), core::ResamplingMode::Bicubic);
        maybeSaveShot(resize, QStringLiteral("dialog-resize"));

        CanvasSizeDialog canvas({800, 600}, 96, core::ColorBgra::black(), core::ColorBgra::white(), nullptr);
        QCOMPARE(canvas.anchor(), core::Anchor::Center);
        canvas.setAnchor(core::Anchor::BottomRight);
        QCOMPARE(canvas.findChild<QComboBox*>(QStringLiteral("anchor"))->currentIndex(), 8);
        canvas.findChild<QSpinBox*>(QStringLiteral("width"))->setValue(900);
        QCOMPARE(canvas.imageSize(), (core::Size{900, 600})); // not linked
        maybeSaveShot(canvas, QStringLiteral("dialog-canvas-size"));
    }

    void colorEditorChannels() {
        QWidget host;
        ColorEditor editor(&host);
        QColor edited;
        connect(&editor, &ColorEditor::colorEdited, &host, [&](const QColor& c) { edited = c; });
        editor.setColor(QColor(0x4F, 0x6B, 0xED));
        QVERIFY(!edited.isValid()); // setColor does not report a user change
        auto spins = editor.sliderPart()->findChildren<QSpinBox*>();
        QCOMPARE(spins.size(), 7);
        QCOMPARE(spins[0]->value(), 0x4F); // R
        QCOMPARE(spins[3]->value(), 229);  // H
        auto* hex = editor.sliderPart()->findChild<QLineEdit*>();
        QCOMPARE(hex->text(), QStringLiteral("#4F6BED"));

        spins[0]->setValue(255); // R via the number field
        QCOMPARE(edited, QColor(255, 0x6B, 0xED));
        QTest::keyClicks(hex, QStringLiteral("")); // nothing
        hex->setText(QString());
        QTest::keyClicks(hex, QStringLiteral("80FF0000")); // AARRGGBB
        QCOMPARE(edited.red(), 255);
        QCOMPARE(edited.alpha(), 0x80);
        QCOMPARE(spins[6]->value(), 0x80);

        // Gray: saturation 0 – the hue stays put so the sliders do not jump.
        editor.setColor(QColor(0, 0, 255));
        spins[4]->setValue(0);
        QCOMPARE(spins[3]->value(), 240);
        spins[4]->setValue(100);
        QCOMPARE(edited, QColor(0, 0, 255));

        // Black from the palette: like white and gray, saturation 0 (point in the middle of the
        // wheel), the hue stays
        editor.setColor(QColor(0xE0, 0x30, 0x30));
        QVERIFY(spins[4]->value() > 50);
        editor.setColor(Qt::black);
        QCOMPARE(spins[4]->value(), 0); // S
        QCOMPARE(spins[5]->value(), 0); // V
        QCOMPARE(spins[3]->value(), 0); // H of the red before
        // Dragging the value to 0 and back keeps the saturation
        editor.setColor(QColor(0xE0, 0x30, 0x30));
        const int saturation = spins[4]->value();
        spins[5]->setValue(0);
        spins[5]->setValue(88);
        QCOMPARE(spins[4]->value(), saturation);
    }

    void colorDialogLessMore() {
        // DLG-COLOR: "Less/More" hides the sliders and is remembered; screen color picker present.
        {
            ColorDialog d(QStringLiteral("Primary Color"), Qt::red, defaultPalette(), nullptr);
            d.show();
            QVERIFY(QTest::qWaitForWindowExposed(&d));
            QVERIFY(d.findChild<QAbstractButton*>(QStringLiteral("screenColorPicker")));
            QVERIFY(d.isExpanded());
            const int wide = d.width();
            d.findChild<QPushButton*>(QStringLiteral("colorDialogMore"))->click();
            QVERIFY(!d.isExpanded());
            QTRY_VERIFY(d.width() < wide);
            QCOMPARE(d.color(), QColor(Qt::red));
        }
        ColorDialog again(QStringLiteral("Primary Color"), Qt::red, defaultPalette(), nullptr);
        QVERIFY(!again.isExpanded());
        again.findChild<QPushButton*>(QStringLiteral("colorDialogMore"))->click();
        QVERIFY(again.isExpanded());
    }

    /// Interactive controls without an accessible name (screen readers, AT-SPI).
    static QStringList unnamedControls(QWidget* root) {
        QStringList out;
        for (QWidget* w : root->findChildren<QWidget*>()) {
            const bool interactive = qobject_cast<QAbstractButton*>(w) || qobject_cast<QAbstractSlider*>(w) ||
                                     qobject_cast<QLineEdit*>(w) || qobject_cast<QComboBox*>(w) ||
                                     qobject_cast<QAbstractSpinBox*>(w) ||
                                     (w->focusPolicy() & Qt::TabFocus && !qobject_cast<QAbstractScrollArea*>(w) &&
                                      w->metaObject() != &QWidget::staticMetaObject);
            if (!interactive || qobject_cast<QScrollBar*>(w) || !w->isVisibleTo(root) || qobject_cast<QLineEdit*>(w->parentWidget()) ||
                qobject_cast<QAbstractSpinBox*>(w->parentWidget()) || qobject_cast<QComboBox*>(w->parentWidget())) {
                continue;
            }
            QAccessibleInterface* a = QAccessible::queryAccessibleInterface(w);
            if (!a || a->text(QAccessible::Name).trimmed().isEmpty()) {
                out << QStringLiteral("%1 \"%2\" in %3")
                           .arg(QString::fromLatin1(w->metaObject()->className()), w->objectName(),
                                w->parentWidget() ? QString::fromLatin1(w->parentWidget()->metaObject()->className())
                                                  : QString());
            }
        }
        out.removeDuplicates();
        return out;
    }

    /// Controls that cannot be reached with Tab (keyboard operation).
    static QStringList unreachableControls(QWidget* root) {
        QStringList out;
        for (QWidget* w : root->findChildren<QWidget*>()) {
            const bool interactive = qobject_cast<QAbstractButton*>(w) || qobject_cast<QAbstractSlider*>(w) ||
                                     qobject_cast<QLineEdit*>(w) || qobject_cast<QComboBox*>(w) ||
                                     qobject_cast<QAbstractSpinBox*>(w);
            if (!interactive || qobject_cast<QScrollBar*>(w) || !w->isVisibleTo(root) || !w->isEnabled() || (w->focusPolicy() & Qt::TabFocus) ||
                w->property("zenKeyboardAlternative").toBool() || qobject_cast<QLineEdit*>(w->parentWidget()) ||
                qobject_cast<QAbstractSpinBox*>(w->parentWidget()) || qobject_cast<QComboBox*>(w->parentWidget())) {
                continue;
            }
            out << QStringLiteral("%1 \"%2\" (%3) in %4")
                       .arg(QString::fromLatin1(w->metaObject()->className()), w->objectName(), w->accessibleName(),
                            w->parentWidget() ? QString::fromLatin1(w->parentWidget()->metaObject()->className())
                                              : QString());
        }
        out.removeDuplicates();
        return out;
    }

    void dialogsKeyboardAndNames() {
        // Phase 7, accessibility: every dialog is keyboard-operable (all controls reachable
        // with Tab, Escape cancels) and names its controls for screen readers.
        auto doc = core::Document::createBlank({80, 60});
        const auto files = io::FileTypeRegistry::createDefault();
        QStringList problems;
        auto check = [&problems](ModernDialog& d, const QString& name) {
            d.show();
            QCoreApplication::processEvents();
            for (const QString& p : unnamedControls(&d)) {
                problems << name + QStringLiteral(": no name: ") + p;
            }
            for (const QString& p : unreachableControls(&d)) {
                problems << name + QStringLiteral(": not reachable with Tab: ") + p;
            }
            QTest::keyClick(&d, Qt::Key_Escape);
            if (d.isVisible()) {
                problems << name + QStringLiteral(": Escape does not close");
                d.close();
            }
        };
        { NewImageDialog d({800, 600}, 96, nullptr); check(d, QStringLiteral("New")); }
        { ResizeImageDialog d({800, 600}, 96, nullptr); check(d, QStringLiteral("Resize")); }
        { CanvasSizeDialog d({800, 600}, 96, core::ColorBgra::black(), core::ColorBgra::white(), nullptr);
          check(d, QStringLiteral("Canvas Size")); }
        { LayerPropertiesDialog d(*doc, 0, nullptr); check(d, QStringLiteral("Layer Properties")); }
        { ColorProfileDialog d(QByteArray(), nullptr); check(d, QStringLiteral("Color Profile")); }
        { RotateZoomDialog d(*doc, nullptr); check(d, QStringLiteral("Rotate / Zoom")); }
        { ColorDialog d(QStringLiteral("Color"), Qt::red, defaultPalette(), nullptr); check(d, QStringLiteral("Color")); }
        { AboutDialog d(nullptr); check(d, QStringLiteral("About")); }
        { WhatsNewDialog d(nullptr); check(d, QStringLiteral("What's New")); }
        { SettingsDialog d(AppSettings::load(), {}, nullptr); check(d, QStringLiteral("Settings")); }
        for (const char* id : {"jpeg", "png", "webp", "tiff", "bmp", "tga", "dds", "gif"}) {
            if (const io::FileType* type = files.byId(id)) {
                SaveOptionsDialog d(*type, *doc, {}, nullptr);
                check(d, QStringLiteral("Save ") + QLatin1String(id));
            }
        }
        for (const auto& effect : effects::EffectRegistry::builtin().all()) {
            if (effect->schema().empty()) {
                continue;
            }
            EffectDialog d(*effect, *doc, effects::PropertyValues::defaults(effect->schema()), {}, nullptr);
            check(d, QString::fromStdString(effect->info().name));
        }
        problems.removeDuplicates();
        if (!problems.isEmpty()) {
            qWarning().noquote() << problems.join(QLatin1Char('\n'));
        }
        QCOMPARE(problems.size(), 0);
    }

    void accessibleNames() {
        // Phase 7, accessibility: all controls in the main window (with every tool's options bar)
        // and in the dialogs have a name for screen readers.
        MainWindow w({false});
        w.resize(1400, 900);
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        QStringList missing = unnamedControls(&w);
        const auto registry = zen::tools::ToolRegistry::createDefault();
        for (const auto& tool : registry.all()) {
            w.setTool(QString::fromStdString(tool->info().id));
            missing << unnamedControls(&w);
        }
        auto check = [&missing](QWidget* dialog) {
            dialog->show();
            missing << unnamedControls(dialog);
            dialog->close();
        };
        ColorDialog color(QStringLiteral("Primary Color"), Qt::red, defaultPalette(), nullptr);
        check(&color);
        SettingsDialog settings(AppSettings::load(), {}, nullptr);
        settings.show();
        for (int page = 0; page < settings.pageCount(); ++page) {
            settings.setPage(page);
            missing << unnamedControls(&settings);
        }
        settings.close();
        missing.removeDuplicates();
        if (!missing.isEmpty()) {
            qWarning().noquote() << missing.join(QLatin1Char('\n'));
        }
        QCOMPARE(missing.size(), 0);
    }

    void displayProfileFromSystem() {
        // Display profile (colord); forced here via $ZEN_DISPLAY_ICC: Display P3.
        QTemporaryDir dir;
        const QString file = dir.filePath(QStringLiteral("display.icc"));
        QColorSpace p3(QColorSpace::DisplayP3);
        p3.setDescription(QStringLiteral("Test P3"));
        {
            QFile f(file);
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write(p3.iccProfile());
        }
        {
            // Real query (no assertion, depends on the machine): must not hang or crash.
            QElapsedTimer timer;
            timer.start();
            const DisplayProfile system = displayProfileFor(QGuiApplication::primaryScreen());
            qInfo().noquote() << "colord:" << (system.description.isEmpty() ? QStringLiteral("(no profile)") : system.description)
                              << system.file << system.problem << timer.elapsed() << "ms";
            QVERIFY(timer.elapsed() < 3000);
        }
        qputenv("ZEN_DISPLAY_ICC", file.toUtf8());
        const DisplayProfile profile = displayProfileFor(nullptr);
        QVERIFY(profile.fromSystem());
        QCOMPARE(profile.description, QStringLiteral("Test P3"));
        QVERIFY(profile.space.isValid());
        {
            MainWindow w({false});
            w.show();
            QVERIFY(QTest::qWaitForWindowExposed(&w));
            QTRY_VERIFY(w.canvas()->displayColorSpace() != QColorSpace(QColorSpace::SRgb));
        }
        // Pure sRGB red is less saturated on a P3 display: the view converts,
        // also for images without an embedded profile.
        auto doc = core::Document::createBlank({8, 8});
        doc->layer(0).surface.setPixel(1, 1, core::ColorBgra::fromRgba(255, 0, 0));
        render::TileCache cache;
        cache.setDocument(doc.get());
        QCOMPARE(cache.tile(0, 0, 0).pixelColor(1, 1), QColor(255, 0, 0));
        cache.setColorManagement(true, profile.space);
        const QColor shown = cache.tile(0, 0, 0).pixelColor(1, 1);
        QVERIFY2(shown.red() < 250 && shown.green() > 20, qPrintable(shown.name()));
        cache.setColorManagement(false, profile.space);
        QCOMPARE(cache.tile(0, 0, 0).pixelColor(1, 1), QColor(255, 0, 0));
        QFile::resize(file, 10); // broken file: sRGB with a notice
        const DisplayProfile broken = displayProfileFor(nullptr);
        QVERIFY(!broken.fromSystem());
        QVERIFY(!broken.problem.isEmpty());
        qunsetenv("ZEN_DISPLAY_ICC");
    }

    void menusMatchOriginal() {
        // Parity audit: menus like the original 5.2 in German (read off under Wine).
        // "|" = separator, ">" = submenu. View deliberately ends with two Linux additions.
        installLanguage(QStringLiteral("de"));
        const auto restore = qScopeGuard([] { installLanguage(QStringLiteral("en")); });
        MainWindow w({false});
        auto items = [&w](const QString& title) {
            QStringList out;
            for (QMenuBar* bar : w.findChildren<QMenuBar*>()) {
                for (QAction* top : bar->actions()) {
                    if (top->text().remove(u'&') != title || !top->menu()) {
                        continue;
                    }
                    for (QAction* a : top->menu()->actions()) {
                        QString text = a->isSeparator() ? QStringLiteral("|") : a->text().remove(u'&');
                        text.replace(QStringLiteral(" …"), QStringLiteral("…"));
                        out << (a->menu() ? QStringLiteral(">") + text : text);
                    }
                }
            }
            return out.join(QStringLiteral("; "));
        };
        QCOMPARE(items(QStringLiteral("Datei")),
                 QStringLiteral("Neu…; Öffnen…; >Zuletzt geöffnete Dateien; >Erfassen; |; Speichern; Speichern unter…; "
                                "Alles speichern; |; Drucken…; |; Schließen; |; Beenden"));
        QCOMPARE(items(QStringLiteral("Bearbeiten")),
                 QStringLiteral("Rückgängig; Wiederholen; |; Ausschneiden; Kopieren; Reduziert kopieren; Einfügen; "
                                "In neue Ebene einfügen; In neues Bild einfügen; |; Auswahl kopieren; >Auswahl einfügen; |; "
                                "Auswahl löschen; Auswahl füllen; Auswahl umkehren; Alles auswählen; Auswahl aufheben"));
        QVERIFY(items(QStringLiteral("Ansicht"))
                    .startsWith(QStringLiteral("Vergrößern; Verkleinern; Ganzes Bild; Auf Auswahl zoomen; Originalgröße; |; "
                                               "Pixel-Raster; Lineale; |; Pixel; Zoll; Zentimeter")));
        QCOMPARE(items(QStringLiteral("Bild")),
                 QStringLiteral("Auf Markierung zuschneiden; Größe ändern…; Leinwandgröße…; |; Horizontal spiegeln; "
                                "Vertikal spiegeln; |; Um 90° im Uhrzeigersinn drehen; "
                                "Um 90° entgegen dem Uhrzeigersinn drehen; Um 180° drehen; |; Farbprofil…; |; Zusammenfassen"));
        QCOMPARE(items(QStringLiteral("Ebenen")),
                 QStringLiteral("Neue Ebene hinzufügen; Ebene löschen; Ebene verdoppeln; Ebene nach unten zusammenführen; "
                                "Ebenen-Sichtbarkeit umschalten; |; Aus Datei importieren…; |; Horizontal spiegeln; "
                                "Vertikal spiegeln; Um 180° rotieren; Drehen / Zoomen…; |; Gehe zur obersten Ebene; "
                                "Gehe zu Ebene oben; Gehe zu Ebene unten; Gehe zur untersten Ebene; |; "
                                "Ebene nach ganz oben verschieben; Ebene aufwärts verschieben; Ebene nach unten verschieben; "
                                "Ebene nach ganz unten verschieben; |; Ebenen-Eigenschaften…"));
        QCOMPARE(items(QStringLiteral("Korrekturen")),
                 QStringLiteral("Alpha umkehren; Auto-Tonwertkorrektur; Belichtung…; Farben umkehren; Farbton / Sättigung…; "
                                "Helligkeit / Kontrast…; Kurven…; Lichter / Schatten…; Schwarzweiß; Sepia…; "
                                "Temperatur / Tönung…; Tontrennung…; Tonwertkorrektur…"));
        // Open Recent: empty "(None)" (German UI here)
        bool recentChecked = false;
        for (QMenuBar* bar : w.findChildren<QMenuBar*>()) {
            for (QAction* top : bar->actions()) {
                if (top->text().remove(u'&') != QStringLiteral("Datei")) {
                    continue;
                }
                for (QAction* a : top->menu()->actions()) {
                    if (a->menu() && a->text().remove(u'&') == QStringLiteral("Zuletzt geöffnete Dateien")) {
                        w.actions().action(QStringLiteral("FILE-03-CLEAR"))->trigger();
                        emit a->menu()->aboutToShow();
                        QCOMPARE(a->menu()->actions().size(), 1);
                        QCOMPARE(a->menu()->actions().first()->text(), QStringLiteral("(Keine)"));
                        recentChecked = true;
                    }
                }
            }
        }
        QVERIFY(recentChecked);
        // Shortcuts of the Layers menu
        const auto key = [&w](const char* id) { return w.actions().action(QString::fromLatin1(id))->shortcut().toString(); };
        QCOMPARE(key("LAY-12"), QStringLiteral("Ctrl+,"));
        QCOMPARE(key("LAY-14"), QStringLiteral("Ctrl+Alt+PgUp"));
        QCOMPARE(key("LAY-16"), QStringLiteral("Alt+PgDown"));
        QCOMPARE(key("LAY-19"), QStringLiteral("Ctrl+Alt+Shift+PgDown"));
        QCOMPARE(key("FILE-07"), QStringLiteral("Ctrl+Alt+S"));
    }

    void layerMenuCommands() {
        MainWindow w({false});
        core::Document* d = w.document();
        QVERIFY(d);
        core::addNewLayer(*d);
        core::addNewLayer(*d);
        QCOMPARE(d->activeLayerIndex(), 2);
        auto run = [&w](const char* id) { w.actions().action(QString::fromLatin1(id))->trigger(); };
        run("LAY-17");
        QCOMPARE(d->activeLayerIndex(), 0);
        run("LAY-15");
        QCOMPARE(d->activeLayerIndex(), 1);
        const int steps = d->history().count();
        run("LAY-14");
        QCOMPARE(d->activeLayerIndex(), 2);
        QCOMPARE(d->history().count(), steps); // "Go to" creates no steps
        run("LAY-12");
        QVERIFY(!d->layer(2).visible);
        QCOMPARE(d->history().item(d->history().position() - 1).name(), std::string("Layer Visibility"));
        run("LAY-19");
        QCOMPARE(d->layer(0).name, std::string("Layer 3"));
        QVERIFY(!w.actions().action(QStringLiteral("LAY-16"))->isEnabled()); // at the very bottom
    }

    void colorProfileDialog() {
        // IMG-11: list as in the original (current first), buttons enabled only for a different profile
        ColorProfileDialog d(QByteArray(), nullptr);
        auto* combo = d.findChild<QComboBox*>(QStringLiteral("newProfile"));
        QStringList names;
        for (int i = 0; i < combo->count(); ++i) {
            names << combo->itemText(i);
        }
        QCOMPARE(names, (QStringList{QStringLiteral("sRGB"), QStringLiteral("Adobe RGB (1998)"), QStringLiteral("Display P3"),
                                     QStringLiteral("Rec. 2020"), QStringLiteral("ProPhoto RGB")}));
        auto* assign = d.findChild<QPushButton*>(QStringLiteral("assignProfile"));
        QVERIFY(!assign->isEnabled());
        d.selectProfile(QStringLiteral("Display P3"));
        QVERIFY(assign->isEnabled());
        QVERIFY(QColorSpace::fromIccProfile(d.chosenProfile()).isValid());
        QCOMPARE(ColorProfileDialog::profileName(d.chosenProfile()), QStringLiteral("Display P3"));
        for (const auto& [name, icc] : ColorProfileDialog::builtinProfiles()) {
            QVERIFY2(icc.isEmpty() || QColorSpace::fromIccProfile(icc).isValid(), qPrintable(name));
        }
        // With an embedded profile: it comes first, sRGB is offered
        ColorProfileDialog p3(d.chosenProfile(), nullptr);
        auto* combo2 = p3.findChild<QComboBox*>(QStringLiteral("newProfile"));
        QCOMPARE(combo2->itemText(0), QStringLiteral("Display P3"));
        QCOMPARE(combo2->itemText(1), QStringLiteral("sRGB"));
        QCOMPARE(p3.findChild<QLabel*>(QStringLiteral("currentProfile"))->text(), QStringLiteral("Display P3"));
    }

    void menuDump() {
        // Parity audit: menu tree as text (only with ZEN_DUMP_MENUS=1)
        if (!qEnvironmentVariableIsSet("ZEN_DUMP_MENUS")) {
            QSKIP("ZEN_DUMP_MENUS not set");
        }
        MainWindow w({false});
        std::function<void(QMenu*, int)> dump = [&](QMenu* menu, int depth) {
            for (QAction* a : menu->actions()) {
                if (a->isSeparator()) {
                    qInfo().noquote() << QString(depth * 2, u' ') + QStringLiteral("----");
                    continue;
                }
                qInfo().noquote() << QString(depth * 2, u' ') + a->text().remove(u'&') + QStringLiteral("   ") +
                                         a->shortcut().toString() + (a->isCheckable() ? QStringLiteral(" [x]") : QString());
                if (a->menu()) {
                    dump(a->menu(), depth + 1);
                }
            }
        };
        for (QMenu* m : w.findChildren<QMenu*>(Qt::FindDirectChildrenOnly)) {
            qInfo().noquote() << QStringLiteral("== ") + m->title().remove(u'&');
            dump(m, 1);
        }
        for (QMenuBar* bar : w.findChildren<QMenuBar*>()) {
            for (QAction* a : bar->actions()) {
                if (a->menu()) {
                    qInfo().noquote() << QStringLiteral("== ") + a->text().remove(u'&');
                    dump(a->menu(), 1);
                }
            }
        }
    }

    void paletteSurvivesRestart() {
        // EDIT-17: the current palette survives a restart.
        QVector<QColor> colors(96, QColor(10, 20, 30));
        colors[5] = QColor(200, 100, 50, 128);
        {
            MainWindow w({false});
            w.findChild<ColorsPanel*>()->setPalette(colors);
        }
        {
            MainWindow w({false});
            QCOMPARE(w.findChild<ColorsPanel*>()->palette(), colors);
            w.actions().action(QStringLiteral("EDIT-17-RESET"))->trigger();
        }
        MainWindow w({false});
        const auto rgba = [](const QVector<QColor>& list) {
            QList<QRgb> out;
            for (const QColor& c : list) {
                out << c.rgba();
            }
            return out;
        };
        QCOMPARE(rgba(w.findChild<ColorsPanel*>()->palette()), rgba(defaultPalette()));
    }

    void colorsPanelExpandedAndPalette() {
        MainWindow w({true});
        w.resize(1280, 800);
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        auto* colors = w.findChild<ColorsPanel*>();
        const QSize compact = colors->size();
        // Compact: color wheel and only the top two palette rows
        auto* palette = colors->findChild<PaletteGrid*>();
        QCOMPARE(palette->visibleRows(), 2);
        QVERIFY(colors->findChild<ColorWheel*>()->isVisible());
        // … and with a transparency bar
        GradientSlider* alpha = nullptr;
        for (auto* g : colors->findChildren<GradientSlider*>()) {
            if (g->accessibleName() == tx("Transparency") && g->isVisible()) {
                alpha = g;
            }
        }
        QVERIFY(alpha);
        emit alpha->valueEdited(128);
        QCOMPARE(colors->primaryColor().alpha(), 128);
        colors->setColors(Qt::black, Qt::white);
        QTest::qWait(50);
        maybeSaveShot(*colors, QStringLiteral("colors-compact"));

        // Swapping really swaps (previously both colors became equal)
        colors->setColors(QColor(10, 20, 30), QColor(200, 210, 220));
        colors->swapColors();
        QCOMPARE(colors->primaryColor(), QColor(200, 210, 220));
        QCOMPARE(colors->secondaryColor(), QColor(10, 20, 30));
        colors->setColors(Qt::black, Qt::white);

        colors->setExpanded(true);
        QVERIFY(colors->isExpanded());
        QCOMPARE(palette->visibleRows(), 0);
        QVERIFY(colors->size().width() > compact.width() && colors->size().height() > compact.height());
        auto* wheel = colors->findChild<ColorWheel*>();
        QVERIFY(wheel && wheel->isVisible());
        QVERIFY(colors->geometry().bottom() <= w.findChild<render::CanvasView*>()->parentWidget()->height());

        // Sliders in the panel edit the primary color
        auto spins = colors->findChildren<QSpinBox*>();
        spins[0]->setValue(200);
        QCOMPARE(colors->primaryColor().red(), 200);
        QCOMPARE(w.canvas()->primaryColor().r, std::uint8_t(200));

        // Clicking the secondary swatch makes it the edit target
        colors->swatchClicked(false);
        spins[2]->setValue(10);
        QCOMPARE(colors->secondaryColor(), QColor(255, 255, 10));
        QCOMPARE(colors->primaryColor().red(), 200);

        // Shift + click on a palette cell stores the primary color there
        auto* grid = colors->findChild<PaletteGrid*>();
        emit grid->colorClicked(5, Qt::LeftButton, Qt::ShiftModifier);
        QCOMPARE(colors->palette()[5], colors->primaryColor());
        w.actions().action(QStringLiteral("EDIT-17-RESET"))->trigger();
        QCOMPARE(colors->palette(), defaultPalette());
        QTest::qWait(50);
        maybeSaveShot(w, QStringLiteral("colors-expanded"));
        maybeSaveShot(*colors, QStringLiteral("colors-expanded-panel"));
        colors->setExpanded(false);
        QCOMPARE(colors->size(), compact);
    }

    void colorDialogEdits() {
        ColorDialog dialog(QStringLiteral("Primary Color"), QColor(0x4F, 0x6B, 0xED), defaultPalette(), nullptr);
        QCOMPARE(dialog.color(), QColor(0x4F, 0x6B, 0xED));
        auto* grid = dialog.findChild<PaletteGrid*>();
        emit grid->colorClicked(0, Qt::LeftButton, Qt::NoModifier);
        QCOMPARE(dialog.color(), defaultPalette()[0]);
        dialog.setColor(QColor(10, 200, 120, 180));
        QCOMPARE(dialog.findChildren<QSpinBox*>()[6]->value(), 180);
        maybeSaveShot(dialog, QStringLiteral("dialog-color"));
    }

    void newImageDialogLinksAspect() {
        NewImageDialog dialog({800, 600}, 96, nullptr);
        auto* width = dialog.findChild<QSpinBox*>(QStringLiteral("width"));
        auto* height = dialog.findChild<QSpinBox*>(QStringLiteral("height"));
        auto* link = dialog.findChild<QAbstractButton*>(QStringLiteral("linkPixels"));
        QVERIFY(width && height && link);
        QVERIFY(!link->isChecked()); // off by default in the original
        width->setValue(1000);
        QCOMPARE(height->value(), 600);
        link->setChecked(true);
        width->setValue(1600);
        QCOMPARE(height->value(), 960);
        QCOMPARE(dialog.imageSize(), (core::Size{1600, 960}));
        QCOMPARE(dialog.dpi(), 96.0);
        maybeSaveShot(dialog, QStringLiteral("dialog-new"));
    }

    void saveOptionsShowsFileSize() {
        const auto registry = io::FileTypeRegistry::createDefault();
        auto doc = core::Document::createBlank({64, 64});
        SaveOptionsDialog dialog(*registry.byId("jpeg"), *doc, {}, nullptr);
        auto* chip = dialog.findChild<QLabel*>(QStringLiteral("fileSizeChip"));
        QVERIFY(chip);
        QVERIFY(dialog.waitForPreview());
        QVERIFY(chip->text().startsWith(QStringLiteral("File size: ")));
        QVERIFY(!chip->text().contains(QStringLiteral("error")));
        QCOMPARE(dialog.values().integer("quality"), 95);
        QCOMPARE(dialog.values().choice("subsampling"), 1);
        // Changing the quality → new file size; "Defaults" resets
        const QString before = chip->text();
        dialog.form()->setNumber(QStringLiteral("quality"), 10);
        QVERIFY(dialog.waitForPreview());
        QCOMPARE(dialog.values().integer("quality"), 10);
        dialog.findChild<QPushButton*>(QStringLiteral("defaults"))->click();
        QVERIFY(dialog.waitForPreview());
        QCOMPARE(dialog.values().integer("quality"), 95);
        QCOMPARE(chip->text(), before);
        maybeSaveShot(dialog, QStringLiteral("dialog-jpeg"));

        // Dependent fields: DDS dithering only for matching formats, gamma only with mipmaps
        {
            SaveOptionsDialog dds(*registry.byId("dds"), *doc, {}, nullptr);
            QVERIFY(!dds.form()->field(QStringLiteral("dither"))->isEnabled());
            QVERIFY(!dds.form()->field(QStringLiteral("gamma"))->isEnabled());
            dds.form()->setNumber(QStringLiteral("format"), 0); // BC1
            dds.form()->setNumber(QStringLiteral("mipmaps"), 1);
            QVERIFY(dds.form()->field(QStringLiteral("dither"))->isEnabled());
            QVERIFY(dds.form()->field(QStringLiteral("gamma"))->isEnabled());
            QVERIFY(dds.waitForPreview());
        }

        // All formats: dialog opens, preview succeeds with default values
        auto photo = core::Document::createBlank({96, 64});
        for (const auto& t : registry.all()) {
            if (t->saveOptions().empty() || !t->info().canSave) {
                continue; // without an encoder (HEIC without x265) the dialog is never offered
            }
            SaveOptionsDialog d(*t, *photo, {}, nullptr);
            QVERIFY2(d.waitForPreview(), t->info().id.c_str());
            auto* c = d.findChild<QLabel*>(QStringLiteral("fileSizeChip"));
            QVERIFY2(!c->text().contains(QStringLiteral("error")), t->info().id.c_str());
            maybeSaveShot(d, QStringLiteral("dialog-save-") + QString::fromStdString(t->info().id));
        }
    }

    void singleInstanceForwardsFiles() {
        QTemporaryDir dir;
        const QString key = QStringLiteral("zen-test-%1").arg(QCoreApplication::applicationPid());
        SingleInstance first(key);
        SingleInstance second(key);
        QVERIFY(!second.forward({QStringLiteral("x.png")})); // nobody there yet
        QVERIFY(first.listen());
        QStringList received;
        int calls = 0;
        connect(&first, &SingleInstance::filesRequested, this, [&](const QStringList& files) {
            received = files;
            ++calls;
        });
        // The second start blocks (like a separate process) – hence in its own thread.
        bool forwarded = false;
        std::thread client([&] { forwarded = second.forward({dir.filePath(QStringLiteral("ä b.png")), QStringLiteral("rel.jpg")}); });
        QTRY_COMPARE(calls, 1);
        client.join();
        QVERIFY(forwarded);
        QCOMPARE(received.size(), 2);
        QCOMPARE(received[0], dir.filePath(QStringLiteral("ä b.png")));
        QCOMPARE(received[1], QDir::current().absoluteFilePath(QStringLiteral("rel.jpg")));
        // Without files: only bring to front
        std::thread empty([&] { forwarded = second.forward({}); });
        QTRY_COMPARE(calls, 2);
        empty.join();
        QVERIFY(forwarded);
        QVERIFY(received.isEmpty());
    }

    void dropOpensOrImportsLayers() {
        MainWindow w({true});
        w.resize(1280, 800);
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        QTemporaryDir dir;
        const QString file = dir.filePath(QStringLiteral("dropped.png"));
        QImage img(30, 20, QImage::Format_ARGB32);
        img.fill(Qt::blue);
        QVERIFY(img.save(file));
        QMimeData mime;
        mime.setUrls({QUrl::fromLocalFile(file), QUrl(QStringLiteral("https://example.invalid/x.png"))});
        auto drop = [&](QPoint pos) {
            QDragEnterEvent enter(pos, Qt::CopyAction, &mime, Qt::LeftButton, Qt::NoModifier);
            QApplication::sendEvent(&w, &enter);
            QVERIFY(enter.isAccepted());
            QDropEvent dropEvent(QPointF(pos), Qt::CopyAction, &mime, Qt::LeftButton, Qt::NoModifier);
            QApplication::sendEvent(&w, &dropEvent);
        };
        auto answer = [](const QString& button) {
            QTimer::singleShot(0, [button] {
                QWidget* dialog = nullptr;
                QTRY_VERIFY((dialog = QApplication::activeModalWidget()) != nullptr);
                maybeSaveShot(*dialog, QStringLiteral("dialog-drop"));
                for (QPushButton* b : dialog->findChildren<QPushButton*>()) {
                    if (b->text() == button) {
                        b->click();
                    }
                }
            });
        };
        const int layers = w.document()->layerCount();
        const QPoint center = w.rect().center();
        answer(QStringLiteral("Add as Layers"));
        drop(center);
        QTRY_COMPARE(w.document()->layerCount(), layers + 1);
        QCOMPARE(w.imageCount(), 1);
        answer(QStringLiteral("Open"));
        drop(center);
        QTRY_COMPARE(w.imageCount(), 2);
        QCOMPARE(w.document()->size(), (core::Size{30, 20}));
        // Non-local URLs alone are rejected
        QMimeData remote;
        remote.setUrls({QUrl(QStringLiteral("https://example.invalid/x.png"))});
        QDragEnterEvent enter(center, Qt::CopyAction, &remote, Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(&w, &enter);
        QVERIFY(!enter.isAccepted());
    }

    void printToPdf() {
        QTemporaryDir dir;
        auto doc = core::Document::createBlank({300, 200});
        QPrinter printer(QPrinter::HighResolution);
        printer.setOutputFormat(QPrinter::PdfFormat);
        printer.setOutputFileName(dir.filePath(QStringLiteral("print.pdf")));
        QVERIFY(printTo(printer, *doc));
        QFile pdf(dir.filePath(QStringLiteral("print.pdf")));
        QVERIFY(pdf.open(QIODevice::ReadOnly));
        QVERIFY(pdf.read(5) == "%PDF-");
    }

    void scanWithSane() {
        // Stand-in for scanimage: one device, delivers a PNG
        QTemporaryDir dir;
        const QString png = dir.filePath(QStringLiteral("scan.png"));
        QImage img(40, 25, QImage::Format_RGB32);
        img.fill(Qt::green);
        QVERIFY(img.save(png));
        const QString script = dir.filePath(QStringLiteral("scanimage"));
        QFile f(script);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write(QStringLiteral("#!/bin/sh\nif [ \"$1\" = -f ]; then printf 'test:0\\tFlatbed with ümlaut\\n'; exit 0; fi\n"
                               "cat '%1'\n").arg(png).toUtf8());
        f.close();
        f.setPermissions(QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
        qputenv("ZEN_SCANIMAGE", script.toUtf8());

        MainWindow w({true});
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        QTimer::singleShot(0, [] {
            QWidget* dialog = nullptr;
            QTRY_VERIFY((dialog = QApplication::activeModalWidget()) != nullptr);
            QCOMPARE(dialog->objectName(), QStringLiteral("scanDialog"));
            auto* devices = dialog->findChild<QComboBox*>();
            QTRY_COMPARE(devices->count(), 1);
            QCOMPARE(devices->currentText(), QStringLiteral("Flatbed with ümlaut"));
            maybeSaveShot(*dialog, QStringLiteral("dialog-scan"));
            for (QPushButton* b : dialog->findChildren<QPushButton*>()) {
                if (b->text() == QStringLiteral("Scan")) {
                    QTRY_VERIFY(b->isEnabled());
                    b->click();
                }
            }
        });
        w.actions().action(QStringLiteral("FILE-04"))->trigger();
        qunsetenv("ZEN_SCANIMAGE");
        QCOMPARE(w.imageCount(), 2);
        QCOMPARE(w.document()->size(), (core::Size{40, 25}));
        QCOMPARE(w.document()->layer(0).surface.pixel(3, 3), core::ColorBgra::fromRgba(0, 255, 0));
    }

    void updateAvailable() {
        // A signed manifest in a local folder with a newer AppImage for this computer
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        UpdateTestKey key;
        const QByteArray content = QByteArray("new AppImage\n").repeated(5000);
        const QString file = dir.filePath(QStringLiteral("Zenolith-new.AppImage"));
        {
            QFile f(file);
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write(content);
        }
        const QString arch = QSysInfo::currentCpuArchitecture() == QLatin1String("arm64")
                                 ? QStringLiteral("aarch64")
                                 : QSysInfo::currentCpuArchitecture();
        const QJsonObject entry{{QStringLiteral("name"), QStringLiteral("Zenolith-new.AppImage")},
                                {QStringLiteral("url"), QUrl::fromLocalFile(file).toString()},
                                {QStringLiteral("size"), double(content.size())},
                                {QStringLiteral("sha256"), QString::fromLatin1(QCryptographicHash::hash(content, QCryptographicHash::Sha256).toHex())}};
        const QByteArray json = QJsonDocument(QJsonObject{
                                                  {QStringLiteral("format"), 1},
                                                  {QStringLiteral("channel"), QStringLiteral("release")},
                                                  {QStringLiteral("version"), QStringLiteral("2026.12.40")},
                                                  {QStringLiteral("commit"), QString(40, u'b')},
                                                  {QStringLiteral("published"), QStringLiteral("2026-12-20T12:00:00Z")},
                                                  {QStringLiteral("page"), QStringLiteral("https://github.com/dotnomi/zenolith/releases")},
                                                  {QStringLiteral("files"), QJsonObject{{QStringLiteral("appimage-") + arch, entry}}},
                                              })
                                    .toJson();
        for (const auto& [name, data] : {std::pair{QStringLiteral("update.json"), json},
                                         std::pair{QStringLiteral("update.json.sig"), key.sign(json)}}) {
            QFile f(dir.filePath(name));
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write(data);
        }
        qputenv("ZEN_UPDATE_URL", QUrl::fromLocalFile(dir.path()).toString().toUtf8());
        qputenv("ZEN_UPDATE_CURRENT_VERSION", "2026.12.39");
        QSettings().setValue(QStringLiteral("updates/notified"), QStringLiteral("2026.12.40")); // no notice
        MainWindow w({true});
        w.resize(1280, 800);
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        auto* button = w.findChild<QPushButton*>(QStringLiteral("updateButton"));
        QVERIFY(button);
        QVERIFY(!button->isVisible());
        w.updater()->check(UpdateChannel::Release, {key.publicKey()});
        QTRY_COMPARE(w.updater()->state(), Updater::State::Available);
        QVERIFY(button->isVisible()); // title bar
        maybeSaveShot(w, QStringLiteral("mainwindow-update-available"));

        // The dialog replaces the AppImage and offers the restart
        const QString target = dir.filePath(QStringLiteral("Zenolith.AppImage"));
        {
            QFile f(target);
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write("old");
        }
        UpdateDialog dialog(*w.updater(), target, &w);
        dialog.show();
        QVERIFY(QTest::qWaitForWindowExposed(&dialog));
        maybeSaveShot(dialog, QStringLiteral("dialog-update"));
        auto* restart = dialog.findChild<QPushButton*>(QStringLiteral("updateRestart"));
        QVERIFY(!restart->isVisible());
        dialog.findChild<QPushButton*>(QStringLiteral("updateInstall"))->click();
        QTRY_COMPARE(w.updater()->state(), Updater::State::Installed);
        QVERIFY(restart->isVisible());
        maybeSaveShot(dialog, QStringLiteral("dialog-update-installed"));
        QFile installed(target);
        QVERIFY(installed.open(QIODevice::ReadOnly));
        QCOMPARE(installed.readAll(), content);
        dialog.reject();
        qunsetenv("ZEN_UPDATE_URL");
        qunsetenv("ZEN_UPDATE_CURRENT_VERSION");
    }

    void pluginExtensions() {
        const int runs = QSettings().value(QStringLiteral("plugin-settings/org.zenolith.test.full/runs"), 0).toInt();
        const QString greeting = QSettings()
                                     .value(QStringLiteral("plugin-settings/org.zenolith.test.full/greeting"),
                                            QStringLiteral("none"))
                                     .toString();
        FullPluginFixture full;
        QVERIFY(full.state);
        QCOMPARE(full.manager->activeCount(), 1);
        const zen::plugins::PluginRecord& record = full.manager->plugins().front();
        QVERIFY2(record.status == zen::plugins::PluginRecord::Status::Active, qPrintable(record.error));
        // Settings and translations
        QCOMPARE(full.state->runs, runs + 1);
        QCOMPARE(QString::fromUtf8(full.state->greeting), greeting);
        QCOMPARE(QSettings().value(QStringLiteral("plugin-settings/org.zenolith.test.full/greeting")).toString(),
                 QStringLiteral("hello"));
        QCOMPARE(QString::fromUtf8(full.state->language), currentLanguage());
        QCOMPARE(QString::fromUtf8(full.state->translated), QStringLiteral("Translated hello"));

        MainWindow::Options options;
        options.plugins = full.manager.get();
        MainWindow w(options);
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        ActionCatalog& a = w.actions();
        QAction* stamp = a.action(FullPluginFixture::id("stamp"));
        QAction* generate = a.action(FullPluginFixture::id("generate"));
        QAction* toggle = a.action(FullPluginFixture::id("toggle"));
        QVERIFY(stamp && generate && toggle);
        QCOMPARE(full.state->events[ZEN_EVENT_TOOL_CHANGED] > 0, true);

        // Menus: at the end of built-in ones, in new menus and submenus
        auto* bar = w.findChild<QMenuBar*>();
        QVERIFY(bar);
        QVERIFY(menuNamed(bar, QStringLiteral("Image"))->actions().contains(stamp));
        QVERIFY(menuNamed(bar, QStringLiteral("File"))->actions().contains(generate));
        QMenu* tests = menuNamed(bar, QStringLiteral("Plugin Tests"));
        QVERIFY(tests && tests->property("pluginMenu").toBool());
        QVERIFY(tests->actions().contains(a.action(FullPluginFixture::id("hello"))));
        QVERIFY(menuNamed(tests, QStringLiteral("More"))->actions().contains(generate));
        QMenu* effects = menuNamed(bar, QStringLiteral("Effects"));
        QMenu* effectSub = menuNamed(effects, QStringLiteral("Plugin Tests"));
        QVERIFY(effectSub && effectSub->actions().contains(toggle));
        QAction* fill = a.action(FullPluginFixture::id("fill"));
        QVERIFY(effectSub->actions().contains(fill));
        QCOMPARE(fill->shortcut(), QKeySequence(QStringLiteral("Ctrl+Alt+Shift+F9")));
        QAction* invert = a.action(FullPluginFixture::id("invert"));
        QVERIFY(menuNamed(bar, QStringLiteral("Adjustments"))->actions().contains(invert));
        QVERIFY(invert->text().endsWith(QStringLiteral("…")));

        // Buttons in the command bar and the title bar
        auto* stampButton = w.findChild<CommandBar*>()->findChild<IconButton*>(FullPluginFixture::id("stamp"));
        QVERIFY(stampButton);
        QVERIFY(w.findChild<TitleBar*>()->findChild<IconButton*>(FullPluginFixture::id("generate")));

        // Availability: without a document, and by the plugin's callback
        while (w.document()) { // the blank image of the start
            a.action(QStringLiteral("FILE-09"))->trigger();
        }
        const int opened = full.state->events[ZEN_EVENT_DOCUMENT_OPENED];
        const int closed = full.state->events[ZEN_EVENT_DOCUMENT_CLOSED];
        QVERIFY(!stamp->isEnabled());
        QVERIFY(generate->isEnabled());
        QVERIFY(!toggle->isEnabled());
        auto* status = w.findChild<QLabel*>(FullPluginFixture::id("layers"));
        QVERIFY(status && !status->isVisible());

        // A new document from the plugin
        generate->trigger();
        QCOMPARE(full.state->open_result, 0);
        QVERIFY(w.document());
        QCOMPARE(w.document()->size(), (zen::core::Size{8, 6}));
        QCOMPARE(w.document()->layerCount(), 1);
        QVERIFY(w.windowTitle().contains(QStringLiteral("Generated")));
        QCOMPARE(full.state->events[ZEN_EVENT_DOCUMENT_OPENED], opened + 1);
        QVERIFY(full.state->events[ZEN_EVENT_DOCUMENT_ACTIVATED] > 0);
        QVERIFY(status->isVisible());
        QCOMPARE(status->text(), QStringLiteral("1 layers"));
        QCOMPARE(status->toolTip(), QStringLiteral("Layers of the image"));
        QVERIFY(stamp->isEnabled());

        // An edit is one history step that can be undone
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression(QStringLiteral("can only be changed between")));
        zen::core::Document& doc = *w.document();
        const int steps = doc.history().count();
        const int changed = full.state->events[ZEN_EVENT_DOCUMENT_CHANGED];
        stampButton->click();
        QCOMPARE(full.state->stamped, 1);
        QCOMPARE(full.state->write_outside_edit, -1);
        QCOMPARE(full.state->begin_twice, -1);
        QCOMPARE(doc.history().count(), steps + 1);
        QCOMPARE(doc.history().item(steps).name(), std::string("Stamp"));
        QCOMPARE(doc.layerCount(), 2);
        QCOMPARE(doc.layer(1).name, std::string("Stamped"));
        QCOMPARE(doc.selection().bounds(), (zen::core::Rect{0, 0, 2, 2}));
        zen::core::ColorBgra pixel{};
        doc.layer(0).surface.readRect({1, 1, 1, 1}, &pixel, 1);
        QCOMPARE(pixel, (zen::core::ColorBgra{0, 0, 255, 255}));
        QCOMPARE(full.state->events[ZEN_EVENT_DOCUMENT_CHANGED], changed + 1); // once, after the edit
        QCOMPARE(status->text(), QStringLiteral("2 layers"));
        doc.undo();
        QCOMPARE(doc.layerCount(), 1);
        doc.layer(0).surface.readRect({1, 1, 1, 1}, &pixel, 1);
        QCOMPARE(pixel, (zen::core::ColorBgra{0, 255, 0, 255}));
        QVERIFY(doc.selection().isEmpty());
        doc.redo();
        QCOMPARE(doc.layerCount(), 2);
        doc.undo();

        // A discarded edit leaves nothing behind
        a.action(FullPluginFixture::id("discard"))->trigger();
        QCOMPARE(doc.layerCount(), 1);
        QCOMPARE(doc.history().count(), steps + 1); // the undone stamp is still there to redo

        // Colors
        const int colorEvents = full.state->events[ZEN_EVENT_COLORS_CHANGED];
        a.action(FullPluginFixture::id("colors"))->trigger();
        QCOMPARE(full.state->primary.r, uint8_t(3));
        QCOMPARE(full.state->primary.b, uint8_t(1));
        QCOMPARE(w.findChild<ColorsPanel*>()->primaryColor(), QColor(3, 2, 1));
        QVERIFY(full.state->events[ZEN_EVENT_COLORS_CHANGED] > colorEvents);

        // Enabled by the plugin's callback when actions are updated
        full.state->toggle_enabled = 1;
        a.action(FullPluginFixture::id("colors"))->trigger();
        QVERIFY(toggle->isEnabled());
        toggle->trigger();
        QCOMPARE(full.state->toggled, 1);

        // A message the user confirms
        QTimer::singleShot(0, [] {
            QWidget* modal = nullptr;
            QTRY_VERIFY((modal = QApplication::activeModalWidget()) != nullptr);
            QVERIFY(qobject_cast<QDialog*>(modal));
            QVERIFY(!modal->findChildren<QLabel*>().isEmpty());
            bool found = false;
            for (QLabel* l : modal->findChildren<QLabel*>()) {
                found = found || l->text().contains(QStringLiteral("Translated hello"));
            }
            QVERIFY(found);
            qobject_cast<QDialog*>(modal)->accept();
        });
        a.action(FullPluginFixture::id("hello"))->trigger();
        QCOMPARE(full.state->hello, 1);

        // Plugin formats open like built-in ones
        const zen::io::FileType& ztst = *full.manager->contributions().fileTypes.front();
        auto source = zen::core::Document::createBlank({4, 4}, {9, 9, 9, 255});
        const zen::io::Bytes bytes = ztst.save(*source, {});
        QTemporaryDir files;
        const QString path = files.filePath(QStringLiteral("test.ztst"));
        zen::io::writeFileAtomic(path.toStdString(), bytes);
        QVERIFY(w.openFile(path));
        QCOMPARE(w.document()->size(), (zen::core::Size{4, 4}));
        QCOMPARE(full.state->events[ZEN_EVENT_DOCUMENT_OPENED], opened + 2);

        // Closing
        a.action(QStringLiteral("FILE-09"))->trigger();
        QCOMPARE(full.state->events[ZEN_EVENT_DOCUMENT_CLOSED], closed + 1);
        maybeSaveShot(w, QStringLiteral("main-window-plugin"));
    }

    void pluginTool() {
        FullPluginFixture full;
        QVERIFY(full.state);
        MainWindow::Options options;
        options.plugins = full.manager.get();
        MainWindow w(options);
        w.resize(1200, 800);
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        QTest::qWait(50);
        QVERIFY(w.document()); // the blank image of the start
        const QString dots = FullPluginFixture::id("dots");

        // In the Tools panel and on its key, with its options in the tool bar
        auto* button = w.findChild<ToolsPanel*>()->findChild<QAbstractButton*>(dots);
        QVERIFY(button && button->isEnabled());
        QTest::keyClick(w.canvas(), Qt::Key_J);
        QCOMPARE(w.currentToolId(), dots);
        QCOMPARE(full.state->tool_activated, 1);
        auto* width = w.findChild<OptionSpin*>(QStringLiteral("optionBrushWidth"));
        QVERIFY(width && width->isVisible());
        width->setValue(4);
        QCOMPARE(w.canvas()->settings().brushWidth, 4);

        // Painting with the mouse: one history step. Whatever the start image is, it is shown whole.
        w.findChild<ColorsPanel*>()->setColors(QColor(10, 200, 30), Qt::white);
        w.actions().action(QStringLiteral("VIEW-05"))->trigger(); // Zoom to Window
        zen::core::Document& doc = *w.document();
        const zen::core::Size size = doc.size();
        QVERIFY(size.width >= 40 && size.height >= 40);
        const int y = size.height / 2;
        const int x0 = size.width / 4;
        const int x1 = size.width * 3 / 4;
        const int mid = size.width / 2;
        const zen::core::ColorBgra before = doc.layer(0).surface.pixel(mid, y);
        const int steps = doc.history().count();
        QWidget* vp = w.canvas()->viewport();
        const QPoint a = w.canvas()->docToView({x0 + 0.5, y + 0.5}).toPoint();
        const QPoint b = w.canvas()->docToView({x1 + 0.5, y + 0.5}).toPoint();
        QVERIFY(vp->rect().contains(a) && vp->rect().contains(b));
        // Straight to the canvas: floating panels may lie over these points.
        // The window edge check looks at the cursor, which earlier tests may have left at an edge.
        auto send = [vp](QEvent::Type type, QPoint at, Qt::MouseButton pressed, Qt::MouseButtons buttons,
                         Qt::KeyboardModifiers modifiers) {
            QCursor::setPos(vp->mapToGlobal(at));
            QMouseEvent event(type, at, vp->mapToGlobal(at), pressed, buttons, modifiers);
            QApplication::sendEvent(vp, &event);
        };
        send(QEvent::MouseButtonPress, a, Qt::LeftButton, Qt::LeftButton, Qt::ShiftModifier);
        for (int i = 1; i <= 40; ++i) {
            QMouseEvent move(QEvent::MouseMove, a + (b - a) * i / 40, vp->mapToGlobal(a + (b - a) * i / 40),
                             Qt::NoButton, Qt::LeftButton, Qt::ShiftModifier);
            QApplication::sendEvent(vp, &move);
        }
        send(QEvent::MouseButtonRelease, b, Qt::LeftButton, Qt::NoButton, Qt::ShiftModifier);
        QCOMPARE(full.state->tool_down, 1);
        QVERIFY(full.state->tool_move >= 40);
        QCOMPARE(full.state->tool_up, 1);
        QCOMPARE(full.state->tool_button, int(ZEN_BUTTON_LEFT));
        QCOMPARE(full.state->tool_modifiers, int(ZEN_MODIFIER_SHIFT));
        QVERIFY(full.state->tool_scale > 0);
        QVERIFY(std::abs(full.state->tool_x - (x1 + 0.5)) < 2 / full.state->tool_scale + 1);
        QCOMPARE(doc.history().count(), steps + 1);
        QCOMPARE(doc.history().item(steps).name(), std::string("Dots"));
        const zen::core::ColorBgra green = zen::core::ColorBgra::fromRgba(10, 200, 30);
        QCOMPARE(doc.layer(0).surface.pixel(x0, y), green);
        QCOMPARE(doc.layer(0).surface.pixel(mid, y), green);
        doc.undo();
        QCOMPARE(doc.layer(0).surface.pixel(mid, y), before);

        // Esc while painting drops the stroke
        send(QEvent::MouseButtonPress, a, Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
        QTest::keyClick(w.canvas(), Qt::Key_Escape);
        QCOMPARE(full.state->tool_cancel, 1);
        send(QEvent::MouseButtonRelease, a, Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
        QCOMPARE(doc.layer(0).surface.pixel(x0, y), before);
        QCOMPARE(doc.history().count(), steps + 1); // only the undone step

        // Enter finishes, another tool deactivates it
        QTest::keyClick(w.canvas(), Qt::Key_Return);
        QVERIFY(full.state->tool_commit >= 1);
        QTest::keyClick(w.canvas(), Qt::Key_B);
        QCOMPARE(w.currentToolId(), QStringLiteral("paintbrush"));
        QCOMPARE(full.state->tool_deactivated, 1);
        maybeSaveShot(w, QStringLiteral("main-window-plugin-tool"));
    }

    void pluginPanelsAndDialogs() {
        FullPluginFixture full;
        QVERIFY(full.state);
        MainWindow::Options options;
        options.plugins = full.manager.get();
        MainWindow w(options);
        w.resize(1200, 800);
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        ActionCatalog& a = w.actions();
        auto api = [](QWidget* widget) { return reinterpret_cast<zen_widget*>(widget); };

        // The panel exists hidden, with a toggle in the title bar
        const QString inspector = FullPluginFixture::id("inspector");
        auto* panel = w.findChild<FloatingPanel*>(inspector);
        QVERIFY(panel && !panel->isVisible());
        QCOMPARE(full.state->panel_built, 1);
        QVERIFY(full.state->bad_parent);
        QVERIFY(w.findChild<TitleBar*>()->findChild<IconButton*>(inspector));
        QVERIFY(a.action(inspector)->isCheckable() && !a.action(inspector)->isChecked());
        a.action(FullPluginFixture::id("show-panel"))->trigger();
        QVERIFY(panel->isVisible());
        QVERIFY(a.action(inspector)->isChecked());
        auto find = [panel](const char* name) { return panel->findChild<QWidget*>(QLatin1String(name)); };

        // Text, button, and values set by the plugin without reporting them back
        auto* label = qobject_cast<QLabel*>(find("label"));
        QVERIFY(label);
        QCOMPARE(label->text(), QStringLiteral("Nothing yet"));
        QCOMPARE(QString::fromUtf8(zen_widget_text(api(find("group")))), QStringLiteral("Layer"));
        const int changes = full.state->changes;
        qobject_cast<QPushButton*>(find("refresh"))->click();
        QCOMPARE(full.state->refreshed, 1);
        QCOMPARE(label->text(), QStringLiteral("%1 layers").arg(w.document()->layerCount()));
        QCOMPARE(zen_widget_value(api(find("slider"))), 42.0);
        QCOMPARE(qobject_cast<QProgressBar*>(find("progress"))->value(), 500);
        QCOMPARE(full.state->changes, changes);

        // Every control reports changes by the user
        auto changed = [&](const char* what) { return QString::fromUtf8(full.state->last_change) == QLatin1String(what); };
        qobject_cast<QCheckBox*>(find("toggle"))->click();
        QVERIFY(changed("toggle"));
        QCOMPARE(full.state->last_value, 0.0);
        find("slider")->findChild<PropertyForm*>()->setNumber(QStringLiteral("value"), 60);
        QVERIFY(changed("slider"));
        QCOMPARE(full.state->last_value, 60.0);
        find("number")->findChild<QDoubleSpinBox*>()->setValue(7);
        QVERIFY(changed("number"));
        QCOMPARE(full.state->last_value, 7.0);
        find("textField")->findChild<QLineEdit*>()->setText(QStringLiteral("xyz"));
        QVERIFY(changed("text"));
        QCOMPARE(QString::fromUtf8(full.state->last_text), QStringLiteral("xyz"));
        find("choice")->findChild<QComboBox*>()->setCurrentIndex(2);
        QVERIFY(changed("choice"));
        QCOMPARE(full.state->last_value, 2.0);
        find("angle")->findChild<PropertyForm*>()->setNumber(QStringLiteral("value"), 90);
        QVERIFY(changed("angle"));
        QCOMPARE(full.state->last_value, 90.0);
        qobject_cast<QListWidget*>(find("list"))->setCurrentRow(1);
        QVERIFY(changed("list"));
        QCOMPARE(full.state->last_value, 1.0);
        auto* tree = qobject_cast<QTreeWidget*>(find("tree"));
        QCOMPARE(tree->topLevelItemCount(), 1);
        tree->setCurrentItem(tree->topLevelItem(0)->child(0));
        QVERIFY(changed("tree"));
        QCOMPARE(full.state->last_value, 1.0);

        // Color and center through the API
        const zen_color tint = zen_widget_color(api(find("color")));
        QCOMPARE(tint.r, uint8_t(10));
        QCOMPARE(tint.b, uint8_t(30));
        zen_widget_set_color(api(find("color")), {1, 2, 3, 255});
        QCOMPARE(zen_widget_color(api(find("color"))).r, uint8_t(3));
        QCOMPARE(zen_widget_point(api(find("pan"))).x, 0.5);
        zen_widget_set_point(api(find("pan")), {-0.25, 0.75});
        QCOMPARE(zen_widget_point(api(find("pan"))).y, 0.75);
        QVERIFY(!changed("pan") && !changed("color")); // set by the plugin: not reported

        // Containers, image, enabling and hiding
        QCOMPARE(qobject_cast<QTabWidget*>(find("tabs"))->count(), 2);
        QCOMPARE(static_cast<QGridLayout*>(find("grid")->layout())->rowCount(), 2);
        QCOMPARE(qobject_cast<QLabel*>(find("image"))->pixmap().size(), QSize(2, 2));
        zen_widget_set_enabled(api(label), 0);
        QVERIFY(!label->isEnabled());
        zen_widget_set_visible(api(label), 0);
        QVERIFY(!label->isVisible());
        zen_widget_set_tooltip(api(label), "Tip");
        QCOMPARE(label->toolTip(), QStringLiteral("Tip"));
        QCOMPARE(zen_widget_value(api(find("label"))), 0.0); // no value: ignored
        zen_widget_set_value(reinterpret_cast<zen_widget*>(&w), 3); // not a building block: ignored

        // The canvas draws, takes the mouse and keys
        QWidget* canvas = find("canvas");
        QVERIFY(canvas);
        const QImage shot = canvas->grab().toImage();
        QVERIFY(full.state->drawn > 0);
        QCOMPARE(QColor(shot.pixel(int(15 * shot.devicePixelRatio()), int(15 * shot.devicePixelRatio()))), QColor(255, 0, 0));
        QCOMPARE(full.state->canvas_width, canvas->width());
        QMouseEvent press(QEvent::MouseButtonPress, QPointF(5, 6), canvas->mapToGlobal(QPointF(5, 6)), Qt::LeftButton,
                          Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(canvas, &press);
        QMouseEvent release(QEvent::MouseButtonRelease, QPointF(5, 6), canvas->mapToGlobal(QPointF(5, 6)), Qt::LeftButton,
                            Qt::NoButton, Qt::NoModifier);
        QApplication::sendEvent(canvas, &release);
        QCOMPARE(full.state->canvas_down, 1);
        QCOMPARE(full.state->canvas_up, 1);
        QCOMPARE(full.state->canvas_x, 5.0);
        QTest::keyClick(canvas, Qt::Key_Q);
        QCOMPARE(QString::fromUtf8(full.state->canvas_text), QStringLiteral("q"));
        maybeSaveShot(*panel, QStringLiteral("panel-plugin"));

        // The panel's toggle hides it again
        a.action(inspector)->trigger();
        QVERIFY(!panel->isVisible());

        // A dialog of the plugin, closed by its own button
        QTimer::singleShot(0, [] {
            QWidget* modal = nullptr;
            QTRY_VERIFY((modal = QApplication::activeModalWidget()) != nullptr);
            QCOMPARE(modal->objectName(), QStringLiteral("pluginDialog"));
            QVERIFY(modal->findChild<QPushButton*>(QStringLiteral("dialogUse")));
            modal->findChild<QWidget*>(QStringLiteral("dialogSlider"))
                ->findChild<PropertyForm*>()
                ->setNumber(QStringLiteral("value"), 7.5);
            maybeSaveShot(*modal, QStringLiteral("dialog-plugin"));
            modal->findChild<QPushButton*>(QStringLiteral("dialogUse"))->click();
        });
        a.action(FullPluginFixture::id("dialog"))->trigger();
        QCOMPARE(full.state->dialog_result, 1);
        QCOMPARE(full.state->dialog_value, 7.5);
        QCOMPARE(full.state->after_close, 0.0);
        // … and canceled
        QTimer::singleShot(0, [] {
            QWidget* modal = nullptr;
            QTRY_VERIFY((modal = QApplication::activeModalWidget()) != nullptr);
            qobject_cast<QDialog*>(modal)->reject();
        });
        a.action(FullPluginFixture::id("dialog"))->trigger();
        QCOMPARE(full.state->dialog_result, 0);

        // A settings page after Zenolith's own
        QSettings().remove(QStringLiteral("plugin-settings/org.zenolith.test.full/fancy"));
        QTimer::singleShot(0, [&] {
            QWidget* modal = nullptr;
            QTRY_VERIFY((modal = QApplication::activeModalWidget()) != nullptr);
            auto* dialog = qobject_cast<SettingsDialog*>(modal);
            const auto close = qScopeGuard([modal] { qobject_cast<QDialog*>(modal)->reject(); });
            QVERIFY(dialog);
            QCOMPARE(dialog->pageCount(), 10);
            auto* page = dialog->findChild<QWidget*>(FullPluginFixture::id("settings"));
            QVERIFY(page);
            QCOMPARE(full.state->settings_built, 1);
            auto* fancy = page->findChild<QCheckBox*>(QStringLiteral("fancy"));
            QVERIFY(fancy && !fancy->isChecked());
            fancy->click();
            QCOMPARE(QSettings().value(QStringLiteral("plugin-settings/org.zenolith.test.full/fancy")).toInt(), 1);
            auto* nav = dialog->findChild<QListWidget*>(QStringLiteral("settingsNav"));
            QCOMPARE(nav->item(9)->text(), QStringLiteral("Full Test"));
            maybeSaveShot(*dialog, QStringLiteral("dialog-settings-plugin-page"));
        });
        w.showSettings(9);
    }

    void installPluginPackage() {
        // The user's own data folder, so nothing is installed for the real user
        QTemporaryDir data;
        const QByteArray oldData = qgetenv("XDG_DATA_HOME");
        qputenv("XDG_DATA_HOME", data.path().toUtf8());
        const auto restoreData = qScopeGuard([oldData] { qputenv("XDG_DATA_HOME", oldData); });
        const QString package = data.filePath(QStringLiteral("hello.zenplugin"));
        QCOMPARE(QProcess::execute(QStringLiteral(ZEN_PYTHON), {QStringLiteral(ZEN_ZENPLUGIN_TOOL), QStringLiteral("pack"),
                                                                QStringLiteral(ZEN_EXAMPLE_FOLDER), QStringLiteral("-o"), package}),
                 0);
        const QString folder = zen::plugins::PluginManager::userDirectory() + QStringLiteral("/org.example.hello");
        QVERIFY(folder.startsWith(data.path()));
        auto answer = [](const QString& button) {
            QTimer::singleShot(0, [button] {
                QWidget* modal = nullptr;
                QTRY_VERIFY((modal = QApplication::activeModalWidget()) != nullptr &&
                            !qobject_cast<SettingsDialog*>(modal));
                for (auto* b : modal->findChildren<QPushButton*>()) {
                    if (b->text() == button) {
                        b->click();
                        return;
                    }
                }
                QFAIL(qPrintable(QStringLiteral("no button %1").arg(button)));
            });
        };

        {
            // Install, then install again: asks before replacing
            SettingsDialog dialog(AppSettings{}, {}, nullptr);
            auto* restart = dialog.findChild<QWidget*>(QStringLiteral("pluginsRestartNote"));
            QVERIFY(dialog.findChild<QPushButton*>(QStringLiteral("installPlugin")));
            QVERIFY(dialog.installPlugin(package));
            QVERIFY(QFileInfo::exists(folder + QStringLiteral("/manifest.json")));
            QVERIFY(!restart->isHidden());
            answer(QStringLiteral("Cancel"));
            QVERIFY(!dialog.installPlugin(package));
            answer(QStringLiteral("Replace"));
            QVERIFY(dialog.installPlugin(package));
            // Not a plugin package: an error, nothing installed
            const QString broken = data.filePath(QStringLiteral("broken.zenplugin"));
            QFile file(broken);
            QVERIFY(file.open(QIODevice::WriteOnly));
            file.write("not a zip");
            file.close();
            answer(QStringLiteral("OK"));
            QVERIFY(!dialog.installPlugin(broken));
        }

        // After a restart it runs: its adjustment and its button are there
        zen::plugins::PluginManager manager;
        manager.loadAll();
        const auto& records = manager.plugins();
        const auto hello = std::find_if(records.begin(), records.end(),
                                        [](const zen::plugins::PluginRecord& r) { return r.id == QLatin1String("org.example.hello"); });
        QVERIFY(hello != records.end());
        QVERIFY2(hello->status == zen::plugins::PluginRecord::Status::Active, qPrintable(hello->error));
        {
            MainWindow::Options options;
            options.plugins = &manager;
            MainWindow w(options);
            w.show();
            QVERIFY(QTest::qWaitForWindowExposed(&w));
            const QString count = QStringLiteral("plugin:org.example.hello/count-layers");
            QVERIFY(w.actions().action(QStringLiteral("plugin:org.example.hello/warm-tone")));
            QVERIFY(w.findChild<CommandBar*>()->findChild<IconButton*>(count));
            QTimer::singleShot(0, [] {
                QWidget* modal = nullptr;
                QTRY_VERIFY((modal = QApplication::activeModalWidget()) != nullptr);
                QVERIFY(modal->findChild<QLabel*>(QString(), Qt::FindChildrenRecursively));
                const auto labels = modal->findChildren<QLabel*>();
                QVERIFY(std::any_of(labels.begin(), labels.end(),
                                    [](QLabel* l) { return l->text().contains(QStringLiteral("1 layers")); }));
                qobject_cast<QDialog*>(modal)->accept();
            });
            w.actions().action(count)->trigger();

            // Removing it from the plugins page asks first and moves it to the trash
            QTimer::singleShot(0, [&] {
                QWidget* modal = nullptr;
                QTRY_VERIFY((modal = QApplication::activeModalWidget()) != nullptr);
                auto* dialog = qobject_cast<SettingsDialog*>(modal);
                const auto close = qScopeGuard([modal] { qobject_cast<QDialog*>(modal)->reject(); });
                QVERIFY(dialog);
                QFrame* card = nullptr;
                for (QFrame* c : dialog->findChildren<QFrame*>(QStringLiteral("infoCard"))) {
                    if (c->property("pluginId").toString() == QLatin1String("org.example.hello")) {
                        card = c;
                    }
                }
                QVERIFY(card);
                auto* remove = card->findChild<QPushButton*>(QStringLiteral("pluginRemove"));
                QVERIFY(remove);
                maybeSaveShot(*dialog, QStringLiteral("dialog-settings-plugins-installed"));
                answer(QStringLiteral("Cancel"));
                remove->click();
                QVERIFY(QFileInfo::exists(folder));
                answer(QStringLiteral("Remove"));
                remove->click();
                QVERIFY(!QFileInfo::exists(folder));
                QVERIFY(!card->isEnabled());
            });
            w.showSettings(7);
        }
        manager.shutdown();
    }

    void pluginSourceParsing() {
        QCOMPARE(parseRepository(QStringLiteral("example/hello")), QStringLiteral("example/hello"));
        QCOMPARE(parseRepository(QStringLiteral(" https://github.com/example/hello.git ")), QStringLiteral("example/hello"));
        QCOMPARE(parseRepository(QStringLiteral("github.com/example/hello/releases/tag/v1")), QStringLiteral("example/hello"));
        QCOMPARE(parseRepository(QStringLiteral("https://gitlab.com/example/hello")), QString());
        QCOMPARE(parseRepository(QStringLiteral("example/../etc")), QString());
        QCOMPARE(parseRepository(QStringLiteral("hello")), QString());
        QCOMPARE(compareVersions(QStringLiteral("1.10.0"), QStringLiteral("1.9")), 1);
        QCOMPARE(compareVersions(QStringLiteral("v1.0"), QStringLiteral("1.0.0")), 0);
        QCOMPARE(compareVersions(QStringLiteral("1.0.0-beta"), QStringLiteral("1.0.0")), -1);
        QCOMPARE(compareVersions(QStringLiteral("0.9"), QStringLiteral("1.0")), -1);
        QVERIFY(PluginSources::catalogUrl(QStringLiteral("http://example.org/catalog.json")).isEmpty());
        QVERIFY(PluginSources::catalogUrl(QStringLiteral("https://example.org/catalog.json")).isValid());
        QVERIFY(PluginSources::catalogUrl(QStringLiteral("nonsense")).isEmpty());
    }

    void installPluginFromRepository() {
        QTemporaryDir data;
        const QByteArray oldData = qgetenv("XDG_DATA_HOME");
        qputenv("XDG_DATA_HOME", data.path().toUtf8());
        const auto restoreData = qScopeGuard([oldData] { qputenv("XDG_DATA_HOME", oldData); });
        FakeGitHub github;
        QVERIFY(github.publish(QStringLiteral("1.0.0")));
        const QString folder = zen::plugins::PluginManager::userDirectory() + QStringLiteral("/org.example.hello");
        PluginSources sources;
        SettingsDialog::Hooks hooks;
        hooks.pluginSources = &sources;

        {
            SettingsDialog dialog(AppSettings{}, hooks, nullptr);
            QVERIFY(dialog.findChild<QPushButton*>(QStringLiteral("installFromRepository")));
            // The user is told where it comes from, that nobody reviewed it, and can say no
            QString asked;
            answerLater(QStringLiteral("Cancel"), &asked);
            std::optional<bool> result;
            dialog.installFromRepository(QStringLiteral("example/hello"), [&](bool ok) { result = ok; });
            QTRY_VERIFY(result.has_value());
            QVERIFY(!*result);
            QVERIFY(asked.contains(QStringLiteral("github.com/example/hello")));
            QVERIFY(asked.contains(QStringLiteral("Example Author")));
            QVERIFY(asked.contains(QStringLiteral("Nobody has reviewed")));
            QVERIFY(!QFileInfo::exists(folder));
            // … or yes
            result.reset();
            answerLater(QStringLiteral("Install"));
            dialog.installFromRepository(QStringLiteral("https://github.com/example/hello"), [&](bool ok) { result = ok; });
            QTRY_VERIFY(result.has_value());
            QVERIFY(*result);
            const zen::plugins::PluginSource source = zen::plugins::readSource(folder);
            QCOMPARE(source.repository, QStringLiteral("example/hello"));
            QVERIFY(source.catalog.isEmpty());
            QCOMPARE(source.sha256.size(), 64);
            // No such repository; a checksum that does not match
            result.reset();
            answerLater(QStringLiteral("OK"), &asked);
            dialog.installFromRepository(QStringLiteral("example/missing"), [&](bool ok) { result = ok; });
            QTRY_VERIFY(result.has_value());
            QVERIFY(!*result);
            QVERIFY(asked.contains(QStringLiteral("example/missing")));
            QVERIFY(github.publish(QStringLiteral("1.0.1"), true));
            result.reset();
            answerLater(QStringLiteral("OK"), &asked);
            dialog.installFromRepository(QStringLiteral("example/hello"), [&](bool ok) { result = ok; });
            QTRY_VERIFY(result.has_value());
            QVERIFY(!*result);
            QVERIFY(asked.contains(QStringLiteral("checksum")));
        }

        // The update check finds a newer release, and the plugins page offers it
        QVERIFY(github.publish(QStringLiteral("1.1.0")));
        zen::plugins::PluginManager manager;
        manager.loadAll();
        std::optional<PluginCheck> check;
        sources.checkUpdates(manager, [&](PluginCheck found) { check = std::move(found); });
        QTRY_VERIFY(check.has_value());
        QCOMPARE(check->updates.size(), size_t(1));
        QCOMPARE(check->updates.at(QStringLiteral("org.example.hello")).version, QStringLiteral("1.1.0"));
        QVERIFY(check->updates.at(QStringLiteral("org.example.hello")).fromRepository.has_value());
        QVERIFY(check->newlyBlocked.empty());
        hooks.plugins = &manager;
        hooks.pluginUpdates = check->updates;
        {
            SettingsDialog dialog(AppSettings{}, hooks, nullptr);
            dialog.setPage(7);
            auto* update = dialog.findChild<QPushButton*>(QStringLiteral("pluginUpdate"));
            QVERIFY(update);
            QCOMPARE(update->text(), QStringLiteral("Update to 1.1.0"));
            maybeSaveShot(dialog, QStringLiteral("dialog-settings-plugins-update"));
            answerLater(QStringLiteral("Install"));
            update->click();
            QTRY_COMPARE(zen::plugins::PluginManager::isEnabled(QStringLiteral("org.example.hello")), true);
            QTRY_VERIFY(QFile(folder + QStringLiteral("/manifest.json")).open(QIODevice::ReadOnly) &&
                        inspectVersion(folder) == QLatin1String("1.1.0"));
            QVERIFY(!dialog.findChild<QWidget*>(QStringLiteral("pluginsRestartNote"))->isHidden());
        }
        manager.shutdown();
        zen::plugins::PluginManager updated;
        std::optional<PluginCheck> none;
        sources.checkUpdates(updated, [&](PluginCheck found) { none = std::move(found); });
        QTRY_VERIFY(none.has_value());
        QVERIFY(none->updates.empty());
    }

    void installPluginFromCatalog() {
        QTemporaryDir data;
        const QByteArray oldData = qgetenv("XDG_DATA_HOME");
        qputenv("XDG_DATA_HOME", data.path().toUtf8());
        const auto restoreData = qScopeGuard([oldData] { qputenv("XDG_DATA_HOME", oldData); });
        const auto clear = qScopeGuard([] {
            PluginSources::setCatalogSources({});
            zen::plugins::PluginManager::setBlockedPlugins({});
        });
        FakeGitHub github;
        QVERIFY(github.publish(QStringLiteral("1.0.0")));
        QVERIFY(github.publish(QStringLiteral("1.1.0"))); // released, but not in the catalog yet
        github.setOfficial({FakeGitHub::catalogPlugin({github.catalogVersion(QStringLiteral("1.0.0"))})});
        const QString folder = zen::plugins::PluginManager::userDirectory() + QStringLiteral("/org.example.hello");
        PluginSources sources;
        auto loadChoice = [&sources]() -> std::optional<CatalogChoice> {
            std::optional<std::vector<Catalog>> catalogs;
            sources.loadCatalogs([&](std::vector<Catalog> loaded) { catalogs = std::move(loaded); });
            if (!QTest::qWaitFor([&] { return catalogs.has_value(); })) {
                return std::nullopt;
            }
            if (!catalogs || catalogs->empty() || catalogs->front().plugins.empty()) {
                return std::nullopt;
            }
            const Catalog& c = catalogs->front();
            const CatalogVersion* version = c.plugins.front().newestUsable();
            if (!version) {
                return std::nullopt;
            }
            return CatalogChoice{c.url, c.name, c.official, c.plugins.front(), *version};
        };
        SettingsDialog::Hooks hooks;
        hooks.pluginSources = &sources;
        {
            SettingsDialog dialog(AppSettings{}, hooks, nullptr);
            const std::optional<CatalogChoice> choice = loadChoice();
            QVERIFY(choice);
            QVERIFY(choice->official);
            QCOMPARE(choice->version.version, QStringLiteral("1.0.0")); // pinned, not the newest release
            QString asked;
            answerLater(QStringLiteral("Install"), &asked);
            std::optional<bool> result;
            dialog.installFromCatalog(*choice, [&](bool ok) { result = ok; });
            QTRY_VERIFY(result.has_value());
            QVERIFY(*result);
            QVERIFY(asked.contains(QStringLiteral("from the official catalog")));
            QVERIFY(asked.contains(QStringLiteral("reviewed this version and its source code")));
            const zen::plugins::PluginSource source = zen::plugins::readSource(folder);
            QCOMPARE(source.catalog, PluginSources::officialCatalog().toString());
            QCOMPARE(source.sha256, QString::fromLatin1(choice->version.sha256));
            QVERIFY(!source.closedSource);

            // A package that does not match the catalog's checksum is not installed
            CatalogChoice tampered = *choice;
            tampered.version.sha256 = QByteArray(64, 'a');
            result.reset();
            answerLater(QStringLiteral("OK"), &asked);
            dialog.installFromCatalog(tampered, [&](bool ok) { result = ok; });
            QTRY_VERIFY(result.has_value());
            QVERIFY(!*result);
            QVERIFY(asked.contains(QStringLiteral("checksum")));
            // Nor one that is another version than the catalog says
            CatalogChoice other = *choice;
            other.version.version = QStringLiteral("9.9.9");
            result.reset();
            answerLater(QStringLiteral("OK"), &asked);
            dialog.installFromCatalog(other, [&](bool ok) { result = ok; });
            QTRY_VERIFY(result.has_value());
            QVERIFY(!*result);
            QVERIFY(asked.contains(QStringLiteral("the catalog lists")));
        }

        // Updates come from the catalog only: the newer release is not offered until it is listed
        {
            zen::plugins::PluginManager manager;
            manager.loadAll();
            const auto stop = qScopeGuard([&manager] { manager.shutdown(); });
            QCOMPARE(manager.plugins().front().catalog, PluginSources::officialCatalog().toString());
            std::optional<PluginCheck> check;
            sources.checkUpdates(manager, [&](PluginCheck found) { check = std::move(found); });
            QTRY_VERIFY(check.has_value());
            QVERIFY(check->updates.empty());
            github.setOfficial({FakeGitHub::catalogPlugin({github.catalogVersion(QStringLiteral("1.0.0")),
                                                           github.catalogVersion(QStringLiteral("1.1.0"))})});
            check.reset();
            sources.checkUpdates(manager, [&](PluginCheck found) { check = std::move(found); });
            QTRY_VERIFY(check.has_value());
            QCOMPARE(check->updates.size(), size_t(1));
            const PluginUpdate& update = check->updates.at(QStringLiteral("org.example.hello"));
            QCOMPARE(update.version, QStringLiteral("1.1.0"));
            QVERIFY(update.fromCatalog.has_value());
            QVERIFY(!update.fromRepository.has_value());
        }

        // Another catalog cannot withdraw a plugin from the official one …
        github.setCatalog(QStringLiteral("example/other"), QStringLiteral("Other"), {},
                          {QJsonObject{{QStringLiteral("id"), QStringLiteral("org.example.hello")}}});
        PluginSources::setCatalogSources({QStringLiteral("example/other")});
        {
            zen::plugins::PluginManager manager;
            manager.loadAll();
            const auto stop = qScopeGuard([&manager] { manager.shutdown(); });
            std::optional<PluginCheck> check;
            sources.checkUpdates(manager, [&](PluginCheck found) { check = std::move(found); });
            QTRY_VERIFY(check.has_value());
            QVERIFY(check->newlyBlocked.empty());
        }
        // … the official catalog can: the plugin is named once, then no longer loaded
        github.setOfficial({FakeGitHub::catalogPlugin({github.catalogVersion(QStringLiteral("1.0.0"))})},
                           {QJsonObject{{QStringLiteral("id"), QStringLiteral("org.example.hello")},
                                        {QStringLiteral("version"), QStringLiteral("1.0.0")},
                                        {QStringLiteral("reason"), QStringLiteral("Test withdrawal.")}}});
        {
            zen::plugins::PluginManager manager;
            manager.loadAll();
            const auto stop = qScopeGuard([&manager] { manager.shutdown(); });
            QCOMPARE(manager.activeCount(), 1);
            std::optional<PluginCheck> check;
            sources.checkUpdates(manager, [&](PluginCheck found) { check = std::move(found); });
            QTRY_VERIFY(check.has_value());
            QCOMPARE(check->newlyBlocked.size(), size_t(1));
            QCOMPARE(check->newlyBlocked.front().first, QStringLiteral("org.example.hello"));
            QVERIFY(check->newlyBlocked.front().second.contains(QStringLiteral("Test withdrawal.")));
        }
        {
            zen::plugins::PluginManager manager;
            manager.loadAll();
            const auto stop = qScopeGuard([&manager] { manager.shutdown(); });
            QCOMPARE(manager.activeCount(), 0);
            QCOMPARE(manager.plugins().front().status, zen::plugins::PluginRecord::Status::Blocked);
            QVERIFY(manager.plugins().front().error.contains(QStringLiteral("Test withdrawal.")));
            hooks.plugins = &manager;
            SettingsDialog dialog(AppSettings{}, hooks, nullptr);
            dialog.setPage(7);
            auto* enabled = dialog.findChild<QCheckBox*>(QStringLiteral("pluginEnabled"));
            QVERIFY(enabled);
            QVERIFY(!enabled->isEnabled());
            QVERIFY(!enabled->isChecked());
            QCOMPARE(dialog.findChild<QLabel*>(QStringLiteral("pluginStatus"))->text(), QStringLiteral("Blocked"));
            maybeSaveShot(dialog, QStringLiteral("dialog-settings-plugins-blocked"));
            // The withdrawn version stays blocked while the catalog cannot be read
            std::optional<PluginCheck> check;
            QFile::remove(github.dir.filePath(QStringLiteral("pages/dotnomi/zenolith-plugin-catalog/catalog.json")));
            sources.checkUpdates(manager, [&](PluginCheck found) { check = std::move(found); });
            QTRY_VERIFY(check.has_value());
            QVERIFY(zen::plugins::PluginManager::blockReason(manager.plugins().front()).has_value());
            hooks.plugins = nullptr;
        }

        // A plugin whose source code is not public says so before it is installed
        github.setOfficial({FakeGitHub::catalogPlugin({github.catalogVersion(QStringLiteral("1.1.0"))}, true)});
        {
            SettingsDialog dialog(AppSettings{}, hooks, nullptr);
            const std::optional<CatalogChoice> choice = loadChoice();
            QVERIFY(choice);
            QVERIFY(choice->plugin.closedSource);
            QString asked;
            answerLater(QStringLiteral("Install"), &asked);
            std::optional<bool> result;
            dialog.installFromCatalog(*choice, [&](bool ok) { result = ok; });
            QTRY_VERIFY(result.has_value());
            QVERIFY(*result);
            QVERIFY(asked.contains(QStringLiteral("source code is not public")));
            QVERIFY(asked.contains(QStringLiteral("replaces the installed version")));
            QVERIFY(zen::plugins::readSource(folder).closedSource);
        }
    }

    void pluginCatalogs() {
        FakeGitHub github;
        QVERIFY(github.publish(QStringLiteral("1.0.0")));
        QJsonObject unusable = FakeGitHub::catalogPlugin({github.catalogVersion(QStringLiteral("1.0.0"), QStringLiteral("sparc"))});
        unusable.insert(QStringLiteral("id"), QStringLiteral("org.example.elsewhere"));
        unusable.insert(QStringLiteral("name"), QStringLiteral("Elsewhere"));
        github.setCatalog(QStringLiteral("example/catalog"), QStringLiteral("Test Catalog"),
                          {FakeGitHub::catalogPlugin({github.catalogVersion(QStringLiteral("1.0.0"))}), unusable,
                           QJsonObject{{QStringLiteral("id"), QStringLiteral("no versions")}, {QStringLiteral("name"), QStringLiteral("Broken")}}});
        const QString missing = QUrl::fromLocalFile(github.dir.filePath(QStringLiteral("missing.json"))).toString();
        PluginSources::setCatalogSources({});
        const auto clear = qScopeGuard([] {
            PluginSources::setCatalogSources({});
            PluginSources::setOfficialCatalogEnabled(true);
        });
        PluginSources sources;
        PluginRepositoryDialog dialog(sources, nullptr);
        dialog.show();
        auto* state = dialog.findChild<QLabel*>(QStringLiteral("catalogState"));
        QTRY_COMPARE(state->text(), QStringLiteral("The catalogs list no plugins yet.")); // the official one, empty
        auto* catalogs = dialog.findChild<QListWidget*>(QStringLiteral("catalogList"));
        QCOMPARE(catalogs->count(), 1);
        QCOMPARE(catalogs->item(0)->checkState(), Qt::Checked);
        auto* remove = dialog.findChild<QPushButton*>(QStringLiteral("removeCatalog"));
        catalogs->setCurrentRow(0);
        QVERIFY(!remove->isEnabled()); // turned off, not removed
        catalogs->item(0)->setCheckState(Qt::Unchecked);
        QVERIFY(!PluginSources::officialCatalogEnabled());
        QCOMPARE(state->text(), QStringLiteral("No catalog is turned on."));
        catalogs->item(0)->setCheckState(Qt::Checked);
        QVERIFY(PluginSources::officialCatalogEnabled());

        auto* field = dialog.findChild<QLineEdit*>(QStringLiteral("catalogField"));
        auto* add = dialog.findChild<QPushButton*>(QStringLiteral("addCatalog"));
        field->setText(QStringLiteral("nonsense"));
        add->click();
        QVERIFY(state->text().contains(QStringLiteral("not a catalog")));
        field->setText(QStringLiteral("dotnomi/zenolith-plugin-catalog")); // the official one is not added twice
        add->click();
        field->setText(QStringLiteral("example/catalog"));
        add->click();
        field->setText(missing);
        add->click();
        QCOMPARE(PluginSources::catalogSources(), (QStringList{QStringLiteral("example/catalog"), missing}));
        QCOMPARE(catalogs->count(), 3);
        auto* list = dialog.findChild<QListWidget*>(QStringLiteral("catalogPlugins"));
        QTRY_COMPARE(list->count(), 2);
        QVERIFY(list->item(0)->text().startsWith(QStringLiteral("Hello 1.0.0\nExample Author · MIT · open source · Test Catalog")));
        QVERIFY(list->item(1)->text().contains(QStringLiteral("No version of it runs on this computer")));
        QVERIFY(!(list->item(1)->flags() & Qt::ItemIsEnabled));
        QVERIFY(state->text().contains(missing)); // the catalog that cannot be read is named
        maybeSaveShot(dialog, QStringLiteral("dialog-plugin-repository"));
        // Removing the broken catalog
        catalogs->setCurrentRow(2);
        QVERIFY(remove->isEnabled());
        remove->click();
        QCOMPARE(PluginSources::catalogSources(), QStringList{QStringLiteral("example/catalog")});
        QTRY_COMPARE(state->text(), QStringLiteral("Plugins in the catalogs: 1"));
        // Typing a repository, or picking a plugin
        auto* repo = dialog.findChild<QLineEdit*>(QStringLiteral("repositoryField"));
        auto* install = dialog.findChild<QPushButton*>(QStringLiteral("installRepository"));
        repo->setText(QStringLiteral("no repository"));
        QVERIFY(!install->isEnabled());
        auto* selected = dialog.findChild<QPushButton*>(QStringLiteral("installSelected"));
        QTRY_COMPARE(list->count(), 2);
        QVERIFY(!selected->isEnabled());
        list->setCurrentRow(1);
        QVERIFY(!selected->isEnabled());
        list->setCurrentRow(0);
        QVERIFY(selected->isEnabled());
        selected->click();
        QCOMPARE(dialog.result(), int(QDialog::Accepted));
        QVERIFY(dialog.repository().isEmpty());
        QVERIFY(dialog.catalogChoice().has_value());
        QCOMPARE(dialog.catalogChoice()->plugin.id, QStringLiteral("org.example.hello"));
        QCOMPARE(dialog.catalogChoice()->version.version, QStringLiteral("1.0.0"));
        QVERIFY(!dialog.catalogChoice()->official);
    }

    void pluginsPage() {
        // Three plugins: one runs (using a function treated as deprecated), one fails, one is too new.
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        for (const char* name : {"good", "failing", "newer"}) {
            QVERIFY(QFile::copy(QStringLiteral(ZEN_TEST_PLUGINS "/%1.so").arg(QLatin1String(name)),
                                dir.filePath(QStringLiteral("%1.so").arg(QLatin1String(name)))));
        }
        zen::plugins::PluginOptions options;
        options.directories = {dir.path()};
        options.extraDeprecated.push_back({QStringLiteral("zen_log"), QStringLiteral("zen_log_message"),
                                           QStringLiteral("Test."), QStringLiteral("2027.1.1"), 1, false});
        zen::plugins::PluginManager manager(options);
        manager.loadAll();
        QCOMPARE(manager.activeCount(), 1);

        MainWindow w({true});
        w.setPlugins(&manager);
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        QTimer::singleShot(0, [&] {
            QWidget* modal = nullptr;
            QTRY_VERIFY((modal = QApplication::activeModalWidget()) != nullptr);
            auto* dialog = qobject_cast<SettingsDialog*>(modal);
            const auto close = qScopeGuard([modal] { qobject_cast<QDialog*>(modal)->reject(); });
            QVERIFY(dialog);
            auto* page = dialog->findChild<QWidget*>(QStringLiteral("pluginsPage"));
            QVERIFY(page);
            QVERIFY(!page->findChild<QWidget*>(QStringLiteral("noPlugins")));
            const auto cards = page->findChildren<QFrame*>(QStringLiteral("infoCard"));
            QCOMPARE(cards.size(), 3);
            const auto deprecated = page->findChildren<QLabel*>(QStringLiteral("pluginDeprecated"));
            QCOMPARE(deprecated.size(), 1);
            QVERIFY(deprecated[0]->text().contains(QStringLiteral("zen_log_message")));
            QCOMPARE(page->findChildren<QLabel*>(QStringLiteral("pluginError")).size(), 2);
            maybeSaveShot(*dialog, QStringLiteral("dialog-settings-plugins"));
            // Turning one off is saved and asks for a restart.
            auto* restart = page->findChild<QWidget*>(QStringLiteral("pluginsRestartNote"));
            QVERIFY(restart && !restart->isVisible());
            auto* toggle = cards[0]->findChild<QCheckBox*>(QStringLiteral("pluginEnabled"));
            QVERIFY(toggle && toggle->isChecked());
            toggle->setChecked(false);
            QVERIFY(restart->isVisible());
            QVERIFY(!zen::plugins::PluginManager::isEnabled(cards[0]->property("pluginId").toString()));
            toggle->setChecked(true);
        });
        w.showSettings(7);
        // The notice about a function that may go with the next release comes once.
        QTimer::singleShot(0, [] {
            QWidget* modal = nullptr;
            QTRY_VERIFY((modal = QApplication::activeModalWidget()) != nullptr);
            QVERIFY(modal->findChild<QLabel*>() != nullptr);
            qobject_cast<QDialog*>(modal)->reject();
        });
        w.offerPluginNotices();
        w.offerPluginNotices(); // nothing new: returns without a dialog
        manager.shutdown();
    }

    void settingsDialog() {
        MainWindow w({true});
        w.resize(1280, 800);
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        w.canvas()->settings().brushWidth = 17;
        w.setTool(QStringLiteral("eraser"));
        QTimer::singleShot(0, [&] {
            QWidget* modal = nullptr;
            QTRY_VERIFY((modal = QApplication::activeModalWidget()) != nullptr);
            auto* dialog = qobject_cast<SettingsDialog*>(modal);
            QVERIFY(dialog);
            QCOMPARE(dialog->pageCount(), 9);
            for (int i = 0; i < dialog->pageCount(); ++i) {
                dialog->setPage(i);
                QApplication::processEvents();
                maybeSaveShot(*dialog, QStringLiteral("dialog-settings-%1").arg(i));
            }
            // User interface: takes effect immediately and is saved
            dialog->findChild<QCheckBox*>(QStringLiteral("overscroll"))->setChecked(false);
            QVERIFY(!w.canvas()->options().overscroll);
            dialog->findChild<QCheckBox*>(QStringLiteral("translucentWindows"))->setChecked(false);
            QVERIFY(!FloatingPanel::translucencyEnabled());
            dialog->setPage(0);
            auto* scheme = dialog->findChild<QComboBox*>(QStringLiteral("colorScheme"));
            QCOMPARE(scheme->count(), 3); // System, Light, Dark
            scheme->setCurrentIndex(2); // Dark
            QCOMPARE(Theme::kind(), ThemeKind::Dark);
            maybeSaveShot(w, QStringLiteral("mainwindow-dark-from-settings"));
            // Accent color: presets plus "System"
            QVERIFY(dialog->findChild<QAbstractButton*>(QStringLiteral("accent-system")));
            dialog->findChild<QAbstractButton*>(QStringLiteral("accent-green"))->click();
            QCOMPARE(Theme::kind(), ThemeKind::Dark);
            QCOMPARE(*Theme::accentOverride(), QColor(0x2E, 0x8B, 0x4A));
            maybeSaveShot(*dialog, QStringLiteral("dialog-settings-accent-dark"));
            scheme->setCurrentIndex(1); // Light, accent stays
            QCOMPARE(Theme::kind(), ThemeKind::Light);
            QCOMPARE(*Theme::accentOverride(), QColor(0x2E, 0x8B, 0x4A));
            maybeSaveShot(*dialog, QStringLiteral("dialog-settings-accent-light"));
            // Canvas
            dialog->findChild<QCheckBox*>(QStringLiteral("canvasShadow"))->setChecked(false);
            QVERIFY(!w.canvas()->options().shadow);
            dialog->findChild<QCheckBox*>(QStringLiteral("colorManagement"))->setChecked(false);
            QVERIFY(!w.canvas()->options().colorManagement);
            dialog->findChild<QCheckBox*>(QStringLiteral("colorManagement"))->setChecked(true);
            QVERIFY(w.canvas()->options().colorManagement);
            // Tools: take from the toolbar
            dialog->setPage(2);
            dialog->findChild<QPushButton*>(QStringLiteral("takeFromToolbar"))->click();
            QCOMPARE(dialog->settings().toolDefaults.brushWidth, 17);
            QCOMPARE(dialog->settings().defaultTool, QStringLiteral("eraser"));
            // Updates: channel and automatic check are saved (no check runs: the program did not
            // start its update checks)
            dialog->setPage(6);
            auto* channel = dialog->findChild<QComboBox*>(QStringLiteral("updateChannel"));
            QVERIFY(channel);
            QCOMPARE(channel->count(), 2);
            channel->setCurrentIndex(1);
            QCOMPARE(dialog->settings().updateChannel, UpdateChannel::Nightly);
            dialog->findChild<QCheckBox*>(QStringLiteral("checkForUpdates"))->setChecked(true);
            QCOMPARE(w.updater()->state(), Updater::State::Idle);
            QVERIFY(!dialog->findChild<QPushButton*>(QStringLiteral("showUpdate"))->isVisible());
            // Diagnostics
            QVERIFY(dialog->diagnosticsText().contains(QStringLiteral("Application")));
            dialog->accept();
        });
        w.showSettings();
        const AppSettings saved = AppSettings::load();
        QVERIFY(!saved.overscroll);
        QVERIFY(!saved.canvasShadow);
        QCOMPARE(saved.colorScheme, ColorScheme::Light);
        QCOMPARE(saved.accent, QStringLiteral("green"));
        QCOMPARE(saved.updateChannel, UpdateChannel::Nightly);
        QCOMPARE(saved.checkForUpdates, std::optional<bool>(true));
        QCOMPARE(saved.toolDefaults.brushWidth, 17);
        QCOMPARE(saved.defaultTool, QStringLiteral("eraser"));
        {
            // A new window starts with the saved defaults
            MainWindow second({true});
            QCOMPARE(second.currentToolId(), QStringLiteral("eraser"));
            QCOMPARE(second.canvas()->settings().brushWidth, 17);
            QVERIFY(!second.canvas()->options().shadow);
        }
        // Clean up for the remaining tests
        AppSettings().save();
        FloatingPanel::setTranslucencyEnabled(true);
        Theme::apply(ThemeKind::Light);
    }

    void largeImageBenchmark() {
        // Performance check (phase 7): only with ZEN_BENCH_LARGE=<edge length>, e.g. 32768
        const int edge = qEnvironmentVariableIntValue("ZEN_BENCH_LARGE");
        if (edge <= 0) {
            QSKIP("ZEN_BENCH_LARGE not set");
        }
        auto rss = [] {
            QFile f(QStringLiteral("/proc/self/status"));
            f.open(QIODevice::ReadOnly);
            for (const QByteArray& line : f.readAll().split('\n')) {
                if (line.startsWith("VmRSS:")) {
                    return line.mid(6).trimmed();
                }
            }
            return QByteArray("?");
        };
        QElapsedTimer t;
        MainWindow w({true});
        w.resize(1600, 1000);
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        t.start();
        w.newDocument({edge, edge});
        QApplication::processEvents();
        w.canvas()->fitToWindow();
        w.canvas()->viewport()->repaint();
        qInfo("New image %d² + fit to window: %lld ms, RSS %s", edge, t.restart(), rss().constData());
        w.canvas()->actualSize();
        w.canvas()->viewport()->repaint();
        qInfo("100 %%: %lld ms", t.restart());
        // Paintbrush stroke across the image
        auto* doc = w.document();
        tools::ToolSettings& ts = w.canvas()->settings();
        ts.brushWidth = 50;
        w.setTool(QStringLiteral("paintbrush"));
        tools::Tool* brush = w.canvas()->tool();
        auto ev = [](double x, double y) {
            tools::PointerEvent e;
            e.docX = x;
            e.docY = y;
            e.button = tools::PointerButton::Left;
            return e;
        };
        brush->pointerDown(*w.canvas(), ev(10, 10));
        for (int i = 1; i <= 200; ++i) {
            brush->pointerMove(*w.canvas(), ev(10 + (edge - 20) * i / 200.0, 10 + (edge - 20) * i / 200.0));
        }
        brush->pointerUp(*w.canvas(), ev(edge - 10, edge - 10));
        w.canvas()->viewport()->repaint();
        qInfo("Diagonal stroke: %lld ms, RSS %s", t.restart(), rss().constData());
        doc->undo();
        w.canvas()->viewport()->repaint();
        qInfo("Undo: %lld ms", t.restart());
        w.actions().action(QStringLiteral("LAY-01"))->trigger();
        qInfo("New layer: %lld ms, RSS %s", t.restart(), rss().constData());
        w.actions().action(QStringLiteral("IMG-05"))->trigger(); // flip horizontal
        w.canvas()->viewport()->repaint();
        qInfo("Flip image: %lld ms, RSS %s", t.restart(), rss().constData());
        w.closeDocument();
    }

    void germanTranslation() {
        QVERIFY(installLanguage(QStringLiteral("de")) > 800);
        {
            MainWindow w({true});
            w.resize(1400, 900);
            w.show();
            QVERIFY(QTest::qWaitForWindowExposed(&w));
            w.newDocument({200, 100});
            QCOMPARE(w.document()->layer(0).name, std::string("Hintergrund"));
            w.actions().action(QStringLiteral("LAY-01"))->trigger();
            QCOMPARE(w.document()->layer(1).name, std::string("Ebene 2"));
            QCOMPARE(w.actions().action(QStringLiteral("EDIT-04"))->text(), QStringLiteral("&Kopieren"));
            // Context-dependent wording like the original's German UI
            QCOMPARE(tx("Overlay", "blend mode"), QStringLiteral("Überlagern"));
            QCOMPARE(tx("Overlay"), QStringLiteral("Überlagerung"));
            // No visible text left in English (typical words of the source texts)
            static const QRegularExpression english(
                QStringLiteral("\\b(the|and|or|with|Layer|Image|Selection|File|Colou?r|Tool|Brush|Size|Width|Height)\\b"));
            QStringList leftovers;
            auto check = [&](const QString& text, const QString& where) {
                QString t = text;
                t.remove(u'&');
                if (t.startsWith(QStringLiteral("Noto ")) || t == QSysInfo::prettyProductName()) {
                    return; // font and system names stay as they are ("Fedora Linux 45 (Container Image)")
                }
                if (english.match(t).hasMatch()) {
                    leftovers << where + QStringLiteral(": ") + t;
                }
            };
            for (QAction* a : w.findChildren<QAction*>()) {
                check(a->text(), QStringLiteral("Action"));
                check(a->toolTip(), QStringLiteral("Tooltip"));
            }
            auto scan = [&](QWidget* root) {
                for (QWidget* widget : root->findChildren<QWidget*>()) {
                    if (auto* l = qobject_cast<QLabel*>(widget)) {
                        check(l->text(), QStringLiteral("Label"));
                    } else if (auto* b = qobject_cast<QAbstractButton*>(widget)) {
                        check(b->text(), QStringLiteral("Button"));
                    } else if (auto* c = qobject_cast<QComboBox*>(widget)) {
                        for (int i = 0; i < c->count(); ++i) {
                            check(c->itemText(i), QStringLiteral("List"));
                        }
                    }
                    check(widget->toolTip(), QStringLiteral("Tooltip"));
                    check(widget->accessibleName(), QStringLiteral("Name"));
                }
            };
            scan(&w);
            for (const QString& tool : {QStringLiteral("text"), QStringLiteral("shapes"), QStringLiteral("gradient"),
                                        QStringLiteral("magic-wand"), QStringLiteral("line-curve")}) {
                w.setTool(tool);
                scan(&w);
            }
            QTimer::singleShot(0, [&] {
                for (QWidget* top : QApplication::topLevelWidgets()) {
                    if (auto* dialog = qobject_cast<SettingsDialog*>(top)) {
                        for (int page = 0; page < dialog->pageCount(); ++page) {
                            dialog->setPage(page);
                            scan(dialog);
                        }
                        if (!qEnvironmentVariableIsEmpty("ZEN_SCREENSHOT_DIR")) {
                            dialog->setPage(0);
                            dialog->grab().save(qEnvironmentVariable("ZEN_SCREENSHOT_DIR") +
                                                QStringLiteral("/dialog-settings-de.png"));
                        }
                        dialog->reject();
                    }
                }
            });
            w.showSettings();
            if (!qEnvironmentVariableIsEmpty("ZEN_SCREENSHOT_DIR")) {
                w.grab().save(qEnvironmentVariable("ZEN_SCREENSHOT_DIR") + QStringLiteral("/mainwindow-de.png"));
            }
            leftovers.removeDuplicates();
            QVERIFY2(leftovers.isEmpty(), qPrintable(leftovers.join(u'\n')));
            w.closeDocument();
        }
        installLanguage(QStringLiteral("en"));
        QCOMPARE(tx("Layer %1"), QStringLiteral("Layer %1"));
        if (!qEnvironmentVariableIsEmpty("ZEN_SCREENSHOT_DIR")) { // English counterpart
            MainWindow w({true});
            w.resize(1400, 900);
            w.show();
            QVERIFY(QTest::qWaitForWindowExposed(&w));
            w.newDocument({200, 100});
            w.actions().action(QStringLiteral("LAY-01"))->trigger();
            QApplication::processEvents();
            w.grab().save(qEnvironmentVariable("ZEN_SCREENSHOT_DIR") + QStringLiteral("/mainwindow-en.png"));
            w.closeDocument();
        }
    }

    void appIconMatchesSvg_data() {
        QTest::addColumn<QString>("svgFile");
        QTest::addColumn<int>("size");
        QTest::newRow("large") << QStringLiteral(":/desktop/app.svg") << 128;
        QTest::newRow("medium") << QStringLiteral(":/desktop/app-medium.svg") << 48;
        QTest::newRow("small") << QStringLiteral(":/desktop/app-small.svg") << 16;
    }

    void appIconMatchesSvg() {
        // The app logo (QPainter) and packaging/linux/icons/app*.svg must look the same.
        QFETCH(QString, svgFile);
        QFETCH(int, size);
        QImageReader reader(svgFile);
        if (!reader.canRead()) {
            QSKIP("Qt SVG plugin missing");
        }
        reader.setScaledSize(QSize(size, size));
        const QImage svg = reader.read().convertToFormat(QImage::Format_ARGB32);
        const QImage drawn = appIcon().pixmap(size, size).toImage().convertToFormat(QImage::Format_ARGB32);
        QCOMPARE(drawn.size(), svg.size());
        double sum = 0;
        int worst = 0;
        for (int y = 0; y < svg.height(); ++y) {
            for (int x = 0; x < svg.width(); ++x) {
                const QRgb a = svg.pixel(x, y);
                const QRgb b = drawn.pixel(x, y);
                const int d = std::max({std::abs(qRed(a) - qRed(b)), std::abs(qGreen(a) - qGreen(b)),
                                        std::abs(qBlue(a) - qBlue(b)), std::abs(qAlpha(a) - qAlpha(b))});
                sum += d;
                worst = std::max(worst, d);
            }
        }
        const double mean = sum / (svg.width() * svg.height());
        QVERIFY2(mean < 3.0, qPrintable(QStringLiteral("mean difference %1, max %2").arg(mean).arg(worst)));
    }

    void desktopIntegrationOfPortableBuild() {
        QTemporaryDir home;
        QVERIFY(home.isValid());
        const QString exe = home.path() + QStringLiteral("/My Folder/Zenolith-1.0-x86_64.AppImage");
        QCOMPARE(integrateDesktop(exe, home.path()), QString());
        const QString id = QString::fromUtf8(build::kAppId);
        const QString desktopPath = home.path() + QStringLiteral("/applications/%1.desktop").arg(id);
        QFile desktop(desktopPath);
        QVERIFY(desktop.open(QIODevice::ReadOnly));
        const QString text = QString::fromUtf8(desktop.readAll());
        QVERIFY2(text.contains(QStringLiteral("Exec=\"%1\" %F").arg(exe)), qPrintable(text));
        QVERIFY(text.contains(QStringLiteral("TryExec=") + exe));
        QVERIFY(text.contains(QStringLiteral("MimeType=image/x-pdn;")));
        QVERIFY(text.contains(QStringLiteral("X-Zenolith-Portable=true")));
        // Under X11 the window class is named like the program; only then does the taskbar match the
        // window to the entry (otherwise the generic application icon appears).
        QVERIFY2(text.contains(QStringLiteral("StartupWMClass=") + QString::fromUtf8(build::kTechnicalName) +
                               QStringLiteral("\n")),
                 qPrintable(text));
        for (const QString& file : {QStringLiteral("/mime/packages/%1.xml"), QStringLiteral("/thumbnailers/%1.thumbnailer"),
                                    QStringLiteral("/icons/hicolor/scalable/apps/%1.svg")}) {
            QVERIFY2(QFile::exists(home.path() + file.arg(id)), qPrintable(file));
        }
        QFile thumb(home.path() + QStringLiteral("/thumbnailers/%1.thumbnailer").arg(id));
        QVERIFY(thumb.open(QIODevice::ReadOnly));
        QVERIFY(thumb.readAll().contains(QStringLiteral("Exec=\"%1\" --thumbnail").arg(exe).toUtf8()));
        const QString validator = QStandardPaths::findExecutable(QStringLiteral("desktop-file-validate"));
        if (!validator.isEmpty()) {
            QProcess check;
            check.start(validator, {desktopPath});
            QVERIFY(check.waitForFinished());
            QVERIFY2(check.exitCode() == 0, check.readAllStandardOutput().constData());
        }
        QCOMPARE(removeDesktopIntegration(home.path()), QString());
        QVERIFY(!QFile::exists(desktopPath));
        QVERIFY(!QFile::exists(home.path() + QStringLiteral("/mime/packages/%1.xml").arg(id)));
    }

    void colorManagedDisplay() {
        QFile f(QStringLiteral("/usr/share/color/icc/colord/AdobeRGB1998.icc"));
        if (!f.open(QIODevice::ReadOnly)) {
            QSKIP("AdobeRGB1998.icc not installed");
        }
        const QByteArray icc = f.readAll();
        auto doc = core::Document::createBlank({8, 8}, core::ColorBgra::fromRgba(200, 40, 40));
        core::ImageMetadata meta;
        meta.iccProfile.assign(icc.begin(), icc.end());
        doc->setMetadata(meta);
        render::TileCache cache;
        cache.setDocument(doc.get());
        QVERIFY(cache.colorManaged());
        const QColor shown = cache.tile(0, 0, 0).pixelColor(0, 0);
        // Reference lcms2 (relative colorimetric): Adobe RGB (200, 40, 40) → sRGB (233, 35, 35)
        QVERIFY2(std::abs(shown.red() - 233) <= 2 && std::abs(shown.green() - 35) <= 2 && std::abs(shown.blue() - 35) <= 2,
                 qPrintable(shown.name()));
        QCOMPARE(doc->layer(0).surface.pixel(0, 0), core::ColorBgra::fromRgba(200, 40, 40)); // data unchanged
        cache.setColorManagement(false, QColorSpace(QColorSpace::SRgb));
        QVERIFY(!cache.colorManaged());
        QCOMPARE(cache.tile(0, 0, 0).pixelColor(0, 0), QColor(200, 40, 40));
        // No conversion without a profile
        auto plain = core::Document::createBlank({8, 8});
        cache.setColorManagement(true, QColorSpace(QColorSpace::SRgb));
        cache.setDocument(plain.get());
        QVERIFY(!cache.colorManaged());
        // Broken profile: reported, not converted
        meta.iccProfile.resize(200);
        plain->setMetadata(meta);
        cache.setDocument(plain.get());
        QVERIFY(!cache.colorManaged());
        QVERIFY(cache.profileUnsupported());
    }

    void comboBoxPopupIsTranslucent() {
        // The popup window of combo boxes is transparent, so that only the rounded list shows.
        QWidget host;
        auto* combo = new QComboBox(&host);
        combo->addItems({QStringLiteral("One"), QStringLiteral("Two")});
        host.show();
        QVERIFY(QTest::qWaitForWindowExposed(&host));
        combo->showPopup();
        QWidget* popup = combo->view()->window();
        QVERIFY(popup != &host);
        QTRY_VERIFY(popup->isVisible());
        QVERIFY(popup->testAttribute(Qt::WA_TranslucentBackground));
        QVERIFY(popup->windowFlags().testFlag(Qt::FramelessWindowHint));
        maybeSaveShot(*popup, QStringLiteral("combo-popup"));
        combo->hidePopup();
    }

    void panelHeadersMatch() {
        // All four windows have the same header: pin and close at the same place, same size; the
        // close button of the tools window hides it like the others.
        MainWindow w({true});
        w.resize(1280, 800);
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        const QList<FloatingPanel*> panels = {w.findChild<ToolsPanel*>(), w.findChild<HistoryPanel*>(),
                                              w.findChild<LayersPanel*>(), w.findChild<ColorsPanel*>()};
        for (FloatingPanel* panel : panels) {
            QVERIFY(panel);
            auto* close = panel->findChild<QAbstractButton*>(QStringLiteral("panelClose"));
            auto* pin = panel->findChild<QAbstractButton*>(QStringLiteral("panelPin"));
            QVERIFY(close && pin);
            QCOMPARE(panel->headerHeight(), panels.back()->headerHeight());
            QCOMPARE(close->size(), QSize(24, 24));
            QCOMPARE(pin->size(), QSize(24, 24));
            QCOMPARE(panel->width() - close->x(), 8 + 24);
            QCOMPARE(close->y(), panels.back()->findChild<QAbstractButton*>(QStringLiteral("panelClose"))->y());
            QCOMPARE(close->x() - pin->x(), 24 + 2);
        }
        QVERIFY(!panels.front()->accessibleName().isEmpty());
        panels.front()->findChild<QAbstractButton*>(QStringLiteral("panelClose"))->click();
        QTRY_VERIFY(!panels.front()->isVisible());
        QVERIFY(!w.actions().action(QStringLiteral("WIN-TOOLS"))->isChecked());
        w.actions().action(QStringLiteral("WIN-TOOLS"))->trigger();
        QTRY_VERIFY(panels.front()->isVisible());
        maybeSaveShot(w, QStringLiteral("mainwindow-panels"));
    }

    void colorSwatchesAndActiveHover() {
        // The secondary color leaves a gap around the primary color: its edge and the ring stay
        // visible, whatever the secondary color is.
        QWidget host;
        host.resize(400, 400);
        auto* colors = new ColorsPanel(&host);
        host.show();
        QVERIFY(QTest::qWaitForWindowExposed(&host));
        colors->setColors(Qt::black, QColor(255, 0, 0));
        QWidget* swatches = nullptr;
        for (QWidget* child : colors->findChildren<QWidget*>()) {
            if (child->size() == QSize(72, 100)) {
                swatches = child;
            }
        }
        QVERIFY(swatches);
        const QImage image = swatches->grab().toImage();
        maybeSaveShot(*swatches, QStringLiteral("color-swatches"));
        const qreal dpr = image.devicePixelRatio();
        for (const QPoint at : {QPoint(46, 40), QPoint(49, 40), QPoint(30, 52)}) {
            const QColor c = image.pixelColor(QPointF(at * dpr).toPoint());
            QVERIFY2(!(c.red() > 200 && c.green() < 80), qPrintable(QStringLiteral("red at %1,%2").arg(at.x()).arg(at.y())));
        }
        QVERIFY(image.pixelColor(QPointF(QPoint(60, 60) * dpr).toPoint()).red() > 200); // secondary visible

        // An active ghost button (e.g. an open window) changes its tint on hover
        IconButton button(QStringLiteral("winLayers"), IconButton::Variant::Ghost);
        button.setButtonSize(30);
        button.setCheckable(true);
        button.setChecked(true);
        const QColor resting = button.grab().toImage().pixelColor(3, 15);
        QEnterEvent enter(QPointF(15, 15), QPointF(15, 15), QPointF(15, 15));
        QApplication::sendEvent(&button, &enter);
        const QColor hovered = button.grab().toImage().pixelColor(3, 15);
        QVERIFY(resting != hovered);

        // Everything interactive in the options bar reacts to hovering: sliders, number fields,
        // switches and the tool chip
        auto hoverChanges = [](QWidget& widget, QPoint at) {
            widget.resize(widget.sizeHint().expandedTo(QSize(60, 28)));
            const QColor before = widget.grab().toImage().pixelColor(at);
            widget.setAttribute(Qt::WA_UnderMouse, true);
            const QPointF point(at);
            QEnterEvent enterEvent(point, point, point);
            QApplication::sendEvent(&widget, &enterEvent);
            const QColor after = widget.grab().toImage().pixelColor(at);
            widget.setAttribute(Qt::WA_UnderMouse, false);
            return before != after;
        };
        OptionSlider slider(QStringLiteral("Hardness"), 0, 100, QStringLiteral(" %"));
        QVERIFY(hoverChanges(slider, QPoint(4, 14)));
        OptionSpin spin(QStringLiteral("Size"), 1, 2000, QStringLiteral(" px"));
        QVERIFY(hoverChanges(spin, QPoint(4, 14)));
        Switch toggle;
        toggle.resize(40, 24);
        QVERIFY(hoverChanges(toggle, QPoint(28, 14))); // track, beside the knob
        QComboBox combo;
        combo.addItems({QStringLiteral("System"), QStringLiteral("Dark")});
        QVERIFY(hoverChanges(combo, QPoint(4, 12)));
        QLineEdit line;
        QVERIFY(hoverChanges(line, QPoint(4, 12)));
        QDoubleSpinBox number;
        QVERIFY(hoverChanges(number, QPoint(4, 12)));
        Chip tool;
        tool.setAccent(true);
        tool.setLabel(QStringLiteral("Paintbrush"));
        QVERIFY(hoverChanges(tool, QPoint(4, 14)));

        // Tool tips in the colors of the theme, with rounded, transparent corners
        QToolTip::showText(host.mapToGlobal(QPoint(10, 10)), QStringLiteral("Tip text"), &host);
        QWidget* tip = nullptr;
        QTRY_VERIFY((tip = [] {
            for (QWidget* w : QApplication::topLevelWidgets()) {
                if (w->inherits("QTipLabel") && w->isVisible()) {
                    return w;
                }
            }
            return static_cast<QWidget*>(nullptr);
        }()) != nullptr);
        QVERIFY(tip->testAttribute(Qt::WA_TranslucentBackground));
        const QImage tipImage = tip->grab().toImage();
        maybeSaveShot(*tip, QStringLiteral("tooltip"));
        QCOMPARE(tipImage.pixelColor(0, 0).alpha(), 0);
        QCOMPARE(tipImage.pixelColor(tipImage.width() / 2, 3).rgb(), Theme::color(&tokens::ThemeColors::bgControl).rgb());
        QToolTip::hideText();
    }

    void sliderStepsMatchDecimals() {
        // A slider moves in exactly the steps its number field shows
        SliderField brightness(QStringLiteral("Brightness"), 0.0, 1.0, 0.75, 2, false, nullptr);
        QCOMPARE(brightness.slider()->maximum(), 100);
        brightness.slider()->setValue(37);
        QCOMPARE(brightness.value(), 0.37);
        brightness.setValue(0.123456);
        QCOMPARE(brightness.value(), 0.12);
        QCOMPARE(brightness.slider()->value(), 12);
        QCOMPARE(brightness.field()->singleStep(), 0.01);

        SliderField angle(QStringLiteral("Angle"), -180, 180, 0, 2, false, nullptr);
        QCOMPARE(angle.slider()->maximum(), 36000);
        QCOMPARE(angle.field()->singleStep(), 1.0); // arrow keys: about 1 % of the range
        angle.slider()->setValue(18001);
        QCOMPARE(angle.value(), 0.01);

        SliderField radius(QStringLiteral("Radius"), 0, 100, 25, 1, false, nullptr);
        QCOMPARE(radius.slider()->maximum(), 1000);
        SliderField quality(QStringLiteral("Quality"), 1, 8, 2, 0, false, nullptr);
        QCOMPARE(quality.slider()->maximum(), 7);
        quality.slider()->setValue(3);
        QCOMPARE(quality.value(), 4.0);

        // Logarithmic: fine scale, values rounded to the shown decimals
        SliderField zoom(QStringLiteral("Zoom"), 0.06, 16, 1, 2, true, nullptr);
        for (int s : {0, 123, 517, 1000}) {
            zoom.slider()->setValue(s);
            QCOMPARE(std::round(zoom.value() * 100) / 100, zoom.value());
        }

        // Settings: checkerboard brightness in steps of 0.01
        SettingsDialog dialog(AppSettings::load(), {}, nullptr);
        auto* checker = dialog.findChild<QWidget*>(QStringLiteral("checkerBrightness"));
        QVERIFY(checker);
        QCOMPARE(checker->findChild<QSlider*>()->maximum(), 100);
        QCOMPARE(checker->findChild<QDoubleSpinBox*>()->decimals(), 2);
    }

    void colorSchemeMigration() {
        // Older versions stored "colorScheme" (0 default, 1 blue, 2 light, 3 dark).
        const AppSettings before = AppSettings::load();
        const struct {
            int old;
            ColorScheme scheme;
            const char* accent;
        } cases[] = {{0, ColorScheme::System, ""}, {1, ColorScheme::Light, "blue"},
                     {2, ColorScheme::Light, ""}, {3, ColorScheme::Dark, ""}};
        for (const auto& c : cases) {
            {
                QSettings s;
                s.remove(QStringLiteral("ui/theme"));
                s.remove(QStringLiteral("ui/accent"));
                s.setValue(QStringLiteral("ui/colorScheme"), c.old);
            }
            const AppSettings loaded = AppSettings::load();
            QCOMPARE(loaded.colorScheme, c.scheme);
            QCOMPARE(loaded.accent, QString::fromLatin1(c.accent));
            loaded.save();
            QVERIFY(!QSettings().contains(QStringLiteral("ui/colorScheme")));
            QCOMPARE(AppSettings::load().colorScheme, c.scheme);
        }
        // Unknown accent ids fall back to the system accent color
        QSettings().setValue(QStringLiteral("ui/accent"), QStringLiteral("does-not-exist"));
        QVERIFY(AppSettings::load().accent.isEmpty());
        before.save();
    }

    void themeResolution() {
        SystemAppearance dark{ThemeKind::Dark, QColor(200, 40, 40)};
        // System scheme and system accent follow the desktop
        ResolvedTheme r = resolveTheme(ColorScheme::System, QString(), dark);
        QCOMPARE(r.kind, ThemeKind::Dark);
        QCOMPARE(*r.accent, QColor(200, 40, 40));
        // A fixed scheme keeps the system accent color
        r = resolveTheme(ColorScheme::Light, QString(), dark);
        QCOMPARE(r.kind, ThemeKind::Light);
        QCOMPARE(*r.accent, QColor(200, 40, 40));
        // No system accent: the accent of the tokens stays
        r = resolveTheme(ColorScheme::Light, QString(), SystemAppearance{});
        QVERIFY(!r.accent);
        // A preset replaces the system accent color
        r = resolveTheme(ColorScheme::Dark, QStringLiteral("blue"), dark);
        QCOMPARE(r.kind, ThemeKind::Dark);
        QCOMPARE(*r.accent, QColor(0x1F, 0x6F, 0xD6));
        AppSettings fixed;
        fixed.colorScheme = ColorScheme::Dark;
        fixed.accent = QStringLiteral("teal");
        QVERIFY(!followsSystem(fixed));
        fixed.accent.clear();
        QVERIFY(followsSystem(fixed));
        // The accent replaces the derived colors, text on a light accent turns black
        const auto c = Theme::withAccent(tokens::kDark, ThemeKind::Dark, QColor(255, 230, 0));
        QCOMPARE(Theme::fromArgb(c.accent), QColor(255, 230, 0));
        QCOMPARE(Theme::fromArgb(c.accentText), QColor(Qt::black));
        QVERIFY(c.bgSelected != tokens::kDark.bgSelected);
        Theme::apply(ThemeKind::Dark, QColor(0, 128, 0));
        QCOMPARE(Theme::color(&tokens::ThemeColors::accent), QColor(0, 128, 0));
        Theme::apply(ThemeKind::Light);
        QCOMPARE(Theme::color(&tokens::ThemeColors::accent), Theme::fromArgb(tokens::kLight.accent));
    }

    void toolSettingsRoundTrip() {
        tools::ToolSettings t;
        t.brushWidth = 99;
        t.shapeKind = core::ShapeKind(5);
        t.text.family = "DejaVu Sans";
        t.text.bold = true;
        t.gradientType = core::GradientType::Conical;
        QTemporaryDir dir;
        {
            QSettings s(dir.filePath(QStringLiteral("t.ini")), QSettings::IniFormat);
            writeToolSettings(s, t);
            s.setValue(QStringLiteral("blendMode"), 999); // invalid → default
        }
        QSettings s(dir.filePath(QStringLiteral("t.ini")), QSettings::IniFormat);
        const tools::ToolSettings r = readToolSettings(s);
        QCOMPARE(r.brushWidth, 99);
        QCOMPARE(int(r.shapeKind), 5);
        QCOMPARE(r.text.family, std::string("DejaVu Sans"));
        QVERIFY(r.text.bold);
        QCOMPARE(r.gradientType, core::GradientType::Conical);
        QCOMPARE(r.blendMode, core::BlendMode::Normal);
    }

    void formatting() {
        QCOMPARE(formatZoom(1.0), QStringLiteral("100 %"));
        QCOMPARE(formatZoom(0.0625), QStringLiteral("6,25 %"));
        QCOMPARE(formatZoom(0.66), QStringLiteral("66 %"));
        QCOMPARE(formatBytes(1920.0 * 1080 * 4), QStringLiteral("7,9 MB"));
        QCOMPARE(formatBytes(512), QStringLiteral("512 B"));
    }
};

QTEST_MAIN(TestUi)
#include "tst_ui.moc"
