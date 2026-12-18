// SPDX-License-Identifier: GPL-3.0-or-later
// UI tests (offscreen): icons, actions, main window, dialogs.
#include <zen/core/ImageOperations.h>
#include <zen/core/SelectionOperations.h>
#include <zen/io/FileAccess.h>
#include <zen/io/FileTypeRegistry.h>
#include <zen/render/CanvasView.h>
#include <zen/render/TileCache.h>
#include <zen/tools/ToolRegistry.h>
#include <zen/ui/ActionCatalog.h>
#include <zen/ui/ColorEditor.h>
#include <zen/ui/Dialogs.h>
#include <zen/ui/EffectDialog.h>
#include <zen/ui/Integration.h>
#include <zen/ui/BuildInfo.h>
#include <zen/ui/DesktopIntegration.h>
#include <zen/ui/Language.h>
#include <zen/ui/Translate.h>
#include <zen/ui/SettingsDialog.h>
#include <zen/ui/PropertyForm.h>
#include <zen/ui/LineIcon.h>
#include <zen/ui/MainWindow.h>
#include <zen/ui/Panels.h>
#include <zen/ui/Shell.h>
#include <zen/ui/Theme.h>
#include <zen/ui/Widgets.h>

#include <QAbstractButton>
#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QComboBox>
#include <QRegularExpression>
#include <QImageReader>
#include <QSlider>
#include <QStandardPaths>
#include <QProcess>
#include <QTimer>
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
#include <QSettings>
#include <QSpinBox>
#include <QTemporaryDir>
#include <QPushButton>
#include <QMimeData>
#include <QUrl>
#include <QDropEvent>
#include <QElapsedTimer>
#include <QFile>
#include <QPrinter>
#include <thread>
#include <zen/core/Shapes.h>
#include <zen/core/Stroke.h>
#include <zen/core/Compositor.h>
#include <QTest>

#include <set>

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

QAction* findMenu(QMenuBar* bar, const QString& title) {
    for (QAction* a : bar->actions()) {
        if (a->text() == title) {
            return a;
        }
    }
    return nullptr;
}

} // namespace

class TestUi : public QObject {
    Q_OBJECT

    QTemporaryDir m_config;

private slots:
    void initTestCase() {
        QLocale::setDefault(QLocale(QLocale::German, QLocale::Germany));
        Theme::apply(ThemeKind::Light);
        // Own, empty settings: tests do not depend on the user's configuration.
        QVERIFY(m_config.isValid());
        QSettings::setPath(QSettings::NativeFormat, QSettings::UserScope, m_config.path());
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, m_config.path());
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
        auto* detach = w.actions().action(QStringLiteral("WIN-DETACH"));
        QVERIFY(detach && detach->isCheckable());
        QVERIFY(!detach->isChecked()); // offscreen: docked by default
        QVERIFY(!colors->isWindow());
        const QPoint globalBefore = colors->mapToGlobal(QPoint(0, 0));

        detach->trigger();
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

        // Close and reopen via F8
        w.actions().action(QStringLiteral("WIN-COLORS"))->trigger();
        QVERIFY(!colors->isVisible());
        w.actions().action(QStringLiteral("WIN-COLORS"))->trigger();
        QVERIFY(colors->isVisible() && colors->isWindow());

        detach->trigger(); // dock again
        QVERIFY(!colors->isWindow() && colors->isVisible());
        QVERIFY(w.findChild<render::CanvasView*>()->parentWidget()->rect().contains(colors->geometry()));
        QCOMPARE(QSettings().value(QStringLiteral("panels/detached")).toBool(), false);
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
        w.actions().action(QStringLiteral("VIEW-07"))->trigger();
        QVERIFY(top->isVisible() && left->isVisible());
        QCOMPARE(w.canvas()->x(), canvasX + Ruler::kThickness);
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
    }

    void colorsPanelExpandedAndPalette() {
        MainWindow w({true});
        w.resize(1280, 800);
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        auto* colors = w.findChild<ColorsPanel*>();
        const QSize compact = colors->size();
        colors->setExpanded(true);
        QVERIFY(colors->isExpanded());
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
            if (t->saveOptions().empty()) {
                continue;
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
            QCOMPARE(dialog->pageCount(), 7);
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
            dialog->findChild<QComboBox*>(QStringLiteral("colorScheme"))->setCurrentIndex(3); // Dark
            QCOMPARE(Theme::kind(), ThemeKind::Dark);
            maybeSaveShot(w, QStringLiteral("mainwindow-dark-from-settings"));
            dialog->findChild<QComboBox*>(QStringLiteral("colorScheme"))->setCurrentIndex(1); // Blue
            QCOMPARE(Theme::kind(), ThemeKind::Light);
            QVERIFY(Theme::accentOverride().has_value());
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
            // Diagnostics
            QVERIFY(dialog->diagnosticsText().contains(QStringLiteral("Application")));
            dialog->accept();
        });
        w.showSettings();
        const AppSettings saved = AppSettings::load();
        QVERIFY(!saved.overscroll);
        QVERIFY(!saved.canvasShadow);
        QCOMPARE(saved.colorScheme, ColorScheme::Blue);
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
                if (t.startsWith(QStringLiteral("Noto "))) {
                    return; // font names stay as they are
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

    void themeResolution() {
        SystemAppearance dark{ThemeKind::Dark, QColor(200, 40, 40)};
        ResolvedTheme r = resolveTheme(ColorScheme::Standard, dark);
        QCOMPARE(r.kind, ThemeKind::Dark);
        QCOMPARE(*r.accent, QColor(200, 40, 40));
        r = resolveTheme(ColorScheme::Light, dark);
        QCOMPARE(r.kind, ThemeKind::Light);
        QVERIFY(!r.accent);
        r = resolveTheme(ColorScheme::Blue, dark);
        QCOMPARE(r.kind, ThemeKind::Light);
        QVERIFY(r.accent);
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
