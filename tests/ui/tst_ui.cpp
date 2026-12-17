// SPDX-License-Identifier: GPL-3.0-or-later
// UI tests (offscreen): icons, actions, main window, dialogs.
#include <zen/io/FileAccess.h>
#include <zen/io/FileTypeRegistry.h>
#include <zen/render/CanvasView.h>
#include <zen/ui/ActionCatalog.h>
#include <zen/ui/Dialogs.h>
#include <zen/ui/LineIcon.h>
#include <zen/ui/MainWindow.h>
#include <zen/ui/Panels.h>
#include <zen/ui/Shell.h>
#include <zen/ui/Theme.h>

#include <QAbstractButton>
#include <QAction>
#include <QDir>
#include <QDoubleSpinBox>
#include <QLabel>
#include <QMenu>
#include <QMenuBar>
#include <QPainter>
#include <QSpinBox>
#include <QTemporaryDir>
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

private slots:
    void initTestCase() {
        QLocale::setDefault(QLocale(QLocale::German, QLocale::Germany));
        Theme::apply(ThemeKind::Light);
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
        QVERIFY(!w.actions().action(QStringLiteral("EDIT-03"))->isEnabled());
        QVERIFY(!w.actions().action(QStringLiteral("FX-BLUR-03"))->isEnabled());
        QVERIFY(!w.actions().action(QStringLiteral("EDIT-01"))->isEnabled()); // nothing to undo

        QVERIFY(w.document());
        QCOMPARE(w.document()->size(), (core::Size{800, 600}));
        QCOMPARE(w.documentName(), QStringLiteral("Untitled"));
        QCOMPARE(w.canvas()->scale(), 1.0);
        QVERIFY(w.findChild<ImageTab*>()->isVisible());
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
        QCOMPARE(w.currentToolId(), QStringLiteral("pan"));
        QTest::keyClick(w.canvas(), Qt::Key_Z);
        QCOMPARE(w.currentToolId(), QStringLiteral("zoom"));
        QTest::keyClick(w.canvas(), Qt::Key_B); // Paintbrush: not implemented yet, nothing happens
        QCOMPARE(w.currentToolId(), QStringLiteral("zoom"));
        QTest::keyClick(w.canvas(), Qt::Key_H);
        QCOMPARE(w.currentToolId(), QStringLiteral("pan"));
        auto* zoomButton = w.findChild<QAbstractButton*>(QStringLiteral("zoom"));
        QVERIFY(zoomButton);
        QTest::mouseClick(zoomButton, Qt::LeftButton);
        QCOMPARE(w.currentToolId(), QStringLiteral("zoom"));
        QVERIFY(zoomButton->isChecked());
        auto* brush = w.findChild<QAbstractButton*>(QStringLiteral("paintbrush"));
        QVERIFY(brush && !brush->isEnabled());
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

    // --- Dialogs ------------------------------------------------------------------------------

    void newImageDialogLinksAspect() {
        NewImageDialog dialog({800, 600}, 96, nullptr);
        auto* width = dialog.findChild<QSpinBox*>(QStringLiteral("width"));
        auto* height = dialog.findChild<QSpinBox*>(QStringLiteral("height"));
        QVERIFY(width && height);
        width->setValue(1600);
        QCOMPARE(height->value(), 1200);
        QCOMPARE(dialog.imageSize(), (core::Size{1600, 1200}));
        QCOMPARE(dialog.dpi(), 96.0);
        maybeSaveShot(dialog, QStringLiteral("dialog-new"));
    }

    void saveOptionsShowsFileSize() {
        const auto registry = io::FileTypeRegistry::createDefault();
        auto doc = core::Document::createBlank({64, 64});
        SaveOptionsDialog dialog(*registry.byId("jpeg"), *doc, {}, nullptr);
        auto* chip = dialog.findChild<QLabel*>(QStringLiteral("fileSizeChip"));
        QVERIFY(chip);
        QVERIFY(chip->text().startsWith(QStringLiteral("File size: ")));
        QCOMPARE(dialog.values().at("quality"), 95);
        maybeSaveShot(dialog, QStringLiteral("dialog-jpeg"));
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
