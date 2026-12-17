// SPDX-License-Identifier: GPL-3.0-or-later
// Tests for the tool catalog, registry and zoom levels.
#include <zen/tools/ToolRegistry.h>
#include <zen/tools/ZoomLevels.h>

#include <QTest>

#include <algorithm>
#include <set>

using namespace zen::tools;

namespace {

/// Minimal ToolContext for tool tests without a canvas.
class FakeContext : public ToolContext {
public:
    zen::core::Document* document() override { return nullptr; }
    double scale() const override { return m_scale; }
    void zoomAt(double newScale, double, double) override { m_scale = newScale; }
    void zoomToRect(const RectF& r) override { zoomedTo = r; }
    void scrollBy(double dx, double dy) override {
        scrolledX += dx;
        scrolledY += dy;
    }
    void setCursor(CursorShape) override {}
    void setOverlayRect(std::optional<RectF> r) override { overlay = r; }

    double m_scale = 1.0;
    std::optional<RectF> zoomedTo;
    std::optional<RectF> overlay;
    double scrolledX = 0;
    double scrolledY = 0;
};

PointerEvent at(double x, double y, PointerButton button = PointerButton::Left) {
    PointerEvent e;
    e.docX = e.viewX = x;
    e.docY = e.viewY = y;
    e.button = button;
    return e;
}

} // namespace

class TestTools : public QObject {
    Q_OBJECT

private slots:
    void catalogComplete() {
        const auto& catalog = toolCatalog();
        QCOMPARE(int(catalog.size()), 19);
        std::set<std::string> ids;
        for (std::size_t i = 0; i < catalog.size(); ++i) {
            ids.insert(catalog[i].id);
            QCOMPARE(QString::fromStdString(catalog[i].inventoryId), QStringLiteral("TOOL-%1").arg(i + 1, 2, 10, QChar(u'0')));
            QVERIFY(!catalog[i].statusHint.empty());
        }
        QCOMPARE(int(ids.size()), 19);
    }

    void keyCycling() {
        const ToolRegistry registry = ToolRegistry::createDefault();
        Tool* zoom = registry.nextForKey('Z', nullptr);
        QVERIFY(zoom);
        QCOMPARE(QString::fromStdString(zoom->info().id), QStringLiteral("zoom"));
        QCOMPARE(registry.nextForKey('Z', zoom), zoom); // only tool in the group
        QCOMPARE(QString::fromStdString(registry.nextForKey('H', zoom)->info().id), QStringLiteral("pan"));
        QVERIFY(registry.nextForKey('B', nullptr) == nullptr); // Paintbrush not implemented yet
    }

    void zoomPresetsSorted() {
        const auto presets = zoomPresets();
        QVERIFY(std::is_sorted(presets.begin(), presets.end()));
        QCOMPARE(presets.front(), kMinZoom);
        QCOMPARE(presets.back(), kMaxZoom);
        QVERIFY(std::find(presets.begin(), presets.end(), 1.0) != presets.end());
    }

    void zoomSteps() {
        QCOMPARE(nextZoomIn(1.0), 1.5);
        QCOMPARE(nextZoomOut(1.0), 0.66);
        QCOMPARE(nextZoomIn(1.2), 1.5); // intermediate values snap to the next level
        QCOMPARE(nextZoomOut(1.2), 1.0);
        QCOMPARE(nextZoomIn(kMaxZoom), kMaxZoom);
        QCOMPARE(nextZoomOut(kMinZoom), kMinZoom);
    }

    void zoomToolClickAndDrag() {
        const ToolRegistry registry = ToolRegistry::createDefault();
        Tool* zoom = registry.byId("zoom");
        FakeContext ctx;
        zoom->activate(ctx);
        zoom->pointerDown(ctx, at(10, 10));
        zoom->pointerUp(ctx, at(10, 10));
        QCOMPARE(ctx.scale(), 1.5);
        zoom->pointerDown(ctx, at(10, 10, PointerButton::Right));
        zoom->pointerUp(ctx, at(10, 10, PointerButton::Right));
        QCOMPARE(ctx.scale(), 1.0);

        zoom->pointerDown(ctx, at(10, 10));
        zoom->pointerMove(ctx, at(110, 60));
        QVERIFY(ctx.overlay.has_value());
        zoom->pointerUp(ctx, at(110, 60));
        QVERIFY(!ctx.overlay.has_value());
        QVERIFY(ctx.zoomedTo.has_value());
        QCOMPARE(ctx.zoomedTo->width, 100.0);
        QCOMPARE(ctx.zoomedTo->height, 50.0);
    }

    void panToolScrolls() {
        const ToolRegistry registry = ToolRegistry::createDefault();
        Tool* pan = registry.byId("pan");
        FakeContext ctx;
        pan->pointerDown(ctx, at(100, 100));
        pan->pointerMove(ctx, at(90, 80));
        pan->pointerUp(ctx, at(90, 80));
        // Dragging to the top left moves the image along: the view moves to the bottom right.
        QCOMPARE(ctx.scrolledX, 10.0);
        QCOMPARE(ctx.scrolledY, 20.0);
    }
};

QTEST_APPLESS_MAIN(TestTools)
#include "tst_tools.moc"
