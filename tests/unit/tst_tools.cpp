// SPDX-License-Identifier: GPL-3.0-or-later
// Tests for the tool catalog, registry and zoom levels.
#include <zen/core/Document.h>
#include <zen/core/Selection.h>
#include <zen/core/SelectionOperations.h>
#include <zen/tools/ToolRegistry.h>
#include <zen/tools/ZoomLevels.h>

#include <QTest>

#include <algorithm>
#include <set>

using namespace zen::tools;

namespace zen::core {
char* toString(const Rect& r) {
    return qstrdup(QByteArray("Rect(") + QByteArray::number(r.x) + ',' + QByteArray::number(r.y) + ' ' +
                   QByteArray::number(r.width) + 'x' + QByteArray::number(r.height) + ')');
}
char* toString(const Selection& s) { return toString(s.bounds()); }
char* toString(const PointF& p) { return QTest::toString(QStringLiteral("(%1, %2)").arg(p.x).arg(p.y)); }
} // namespace zen::core

namespace {

/// Minimal ToolContext for tool tests without a canvas.
class FakeContext : public ToolContext {
public:
    zen::core::Document* document() override { return doc; }
    ToolSettings& settings() override { return toolSettings; }
    zen::core::ColorBgra primaryColor() const override { return primary; }
    zen::core::ColorBgra secondaryColor() const override { return secondary; }
    void setPrimaryColor(zen::core::ColorBgra c) override { primary = c; }
    void setSecondaryColor(zen::core::ColorBgra c) override { secondary = c; }

    zen::core::Document* doc = nullptr;
    ToolSettings toolSettings;
    zen::core::ColorBgra primary = zen::core::ColorBgra::black();
    zen::core::ColorBgra secondary = zen::core::ColorBgra::white();
    double scale() const override { return m_scale; }
    void zoomAt(double newScale, double, double) override { m_scale = newScale; }
    void zoomToRect(const RectF& r) override { zoomedTo = r; }
    void scrollBy(double dx, double dy) override {
        scrolledX += dx;
        scrolledY += dy;
    }
    void setCursor(CursorShape) override {}
    void setOverlayRect(std::optional<RectF> r) override { overlay = r; }
    void setOverlayFrame(std::optional<OverlayFrame> f) override { frame = f; }
    void setOverlayHandles(std::optional<OverlayHandles> h) override { handles = h; }
    std::optional<OverlayHandles> handles;

    double m_scale = 1.0;
    std::optional<RectF> zoomedTo;
    std::optional<RectF> overlay;
    std::optional<OverlayFrame> frame;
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
        QCOMPARE(QString::fromStdString(registry.nextForKey('B', nullptr)->info().id), QStringLiteral("paintbrush"));
        QCOMPARE(QString::fromStdString(registry.nextForKey('T', nullptr)->info().id), QStringLiteral("text"));
        QVERIFY(registry.nextForKey('Q', nullptr) == nullptr); // no key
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

    void gradientToolDrawEditFinish() {
        const ToolRegistry registry = ToolRegistry::createDefault();
        Tool* tool = registry.byId("gradient");
        QVERIFY(tool);
        auto doc = zen::core::Document::createBlank({200, 50});
        FakeContext ctx;
        ctx.doc = doc.get();
        tool->activate(ctx);
        // Drag from x=50 to x=150: black on the left, white on the right
        tool->pointerDown(ctx, at(50, 25));
        tool->pointerMove(ctx, at(150, 25));
        tool->pointerUp(ctx, at(150, 25));
        auto& surface = doc->layer(0).surface;
        QCOMPARE(surface.pixel(10, 10), zen::core::ColorBgra::black());
        QCOMPARE(surface.pixel(190, 10), zen::core::ColorBgra::white());
        QCOMPARE(int(surface.pixel(100, 10).r), 127);
        QCOMPARE(doc->history().count(), 1);
        QCOMPARE(QString::fromStdString(doc->history().item(0).name()), QStringLiteral("Gradient"));
        QVERIFY(ctx.handles.has_value());
        QCOMPARE(int(ctx.handles->points.size()), 2);

        // Drag the end point: gradient is recomputed, one edit step
        tool->pointerDown(ctx, at(150, 25));
        tool->pointerMove(ctx, at(100, 25));
        tool->pointerUp(ctx, at(100, 25));
        QCOMPARE(surface.pixel(120, 10), zen::core::ColorBgra::white());
        QCOMPARE(QString::fromStdString(doc->history().item(1).name()), QStringLiteral("Edit Gradient"));

        // Right-click on a point swaps the colors
        tool->pointerDown(ctx, at(50, 25, PointerButton::Right));
        QCOMPARE(surface.pixel(10, 10), zen::core::ColorBgra::white());
        QCOMPARE(doc->history().count(), 3);

        // Changing an option takes effect immediately
        ctx.toolSettings.gradientRepeat = zen::core::GradientRepeat::Triangle;
        tool->settingsChanged(ctx);
        QCOMPARE(doc->history().count(), 4);

        // Undo discards the editing state
        doc->history().undo(*doc);
        tool->documentChanged(ctx);
        QVERIFY(!ctx.handles.has_value());

        // Enter finishes
        tool->pointerDown(ctx, at(0, 0));
        tool->pointerMove(ctx, at(10, 0));
        tool->pointerUp(ctx, at(10, 0));
        QVERIFY(ctx.handles.has_value());
        tool->commit(ctx);
        QVERIFY(!ctx.handles.has_value());
        // Click without dragging draws nothing
        const int before = doc->history().count();
        tool->pointerDown(ctx, at(20, 20));
        tool->pointerUp(ctx, at(20, 20));
        QCOMPARE(doc->history().count(), before);
    }

    void lineCurveTool() {
        const ToolRegistry registry = ToolRegistry::createDefault();
        Tool* tool = registry.byId("line-curve");
        QVERIFY(tool);
        auto doc = zen::core::Document::createBlank({100, 60});
        FakeContext ctx;
        ctx.doc = doc.get();
        ctx.toolSettings.brushWidth = 3;
        tool->activate(ctx);
        tool->pointerDown(ctx, at(10, 30));
        tool->pointerMove(ctx, at(90, 30));
        tool->pointerUp(ctx, at(90, 30));
        auto& surface = doc->layer(0).surface;
        QCOMPARE(surface.pixel(50, 30), zen::core::ColorBgra::black());
        QCOMPARE(surface.pixel(50, 10), zen::core::ColorBgra::white());
        QVERIFY(ctx.handles.has_value());
        QCOMPARE(int(ctx.handles->points.size()), 4);
        QCOMPARE(QString::fromStdString(doc->history().item(0).name()), QStringLiteral("Line / Curve Shape"));
        // Drag an inner point up: the curve follows, the old line disappears
        const double innerX = ctx.handles->points[1].x;
        tool->pointerDown(ctx, at(innerX, 30));
        tool->pointerMove(ctx, at(innerX, 10));
        tool->pointerUp(ctx, at(innerX, 10));
        QCOMPARE(surface.pixel(int(innerX), 30), zen::core::ColorBgra::white());
        QVERIFY(surface.pixel(int(innerX), 10).r < 128);
        QCOMPARE(QString::fromStdString(doc->history().item(1).name()), QStringLiteral("Edit Line / Curve"));
        // Change the curve type
        ctx.toolSettings.curveType = zen::core::CurveType::Bezier;
        tool->settingsChanged(ctx);
        QCOMPARE(QString::fromStdString(doc->history().item(2).name()), QStringLiteral("Change Line Type"));
        // Finish
        tool->commit(ctx);
        QCOMPARE(QString::fromStdString(doc->history().item(3).name()), QStringLiteral("Finish Line / Curve"));
        QVERIFY(!ctx.handles.has_value());
    }

    void shapesTool() {
        const ToolRegistry registry = ToolRegistry::createDefault();
        Tool* tool = registry.byId("shapes");
        QVERIFY(tool);
        auto doc = zen::core::Document::createBlank({100, 100});
        FakeContext ctx;
        ctx.doc = doc.get();
        ctx.toolSettings.shapeDrawType = zen::core::ShapeDrawType::Filled;
        tool->activate(ctx);
        tool->pointerDown(ctx, at(10, 10));
        tool->pointerMove(ctx, at(40, 30));
        tool->pointerUp(ctx, at(40, 30));
        auto& surface = doc->layer(0).surface;
        QCOMPARE(surface.pixel(25, 20), zen::core::ColorBgra::black());
        QCOMPARE(surface.pixel(60, 60), zen::core::ColorBgra::white());
        QCOMPARE(QString::fromStdString(doc->history().item(0).name()), QStringLiteral("Rectangle Shape"));
        QVERIFY(ctx.frame.has_value());
        // Move by dragging inside
        tool->pointerDown(ctx, at(25, 20));
        tool->pointerMove(ctx, at(65, 60));
        tool->pointerUp(ctx, at(65, 60));
        QCOMPARE(surface.pixel(25, 20), zen::core::ColorBgra::white());
        QCOMPARE(surface.pixel(65, 60), zen::core::ColorBgra::black());
        QCOMPARE(QString::fromStdString(doc->history().item(1).name()), QStringLiteral("Edit Rectangle"));
        // Drag the bottom-right handle (now 80,70) outward
        tool->pointerDown(ctx, at(80, 70));
        tool->pointerMove(ctx, at(95, 95));
        tool->pointerUp(ctx, at(95, 95));
        QCOMPARE(surface.pixel(90, 90), zen::core::ColorBgra::black());
        // Changing the shape takes effect immediately: the ellipse leaves the corner empty
        ctx.toolSettings.shapeKind = zen::core::ShapeKind::Ellipse;
        tool->settingsChanged(ctx);
        QCOMPARE(surface.pixel(51, 51), zen::core::ColorBgra::white());
        QCOMPARE(QString::fromStdString(doc->history().item(3).name()), QStringLiteral("Edit Ellipse"));
        tool->commit(ctx);
        QVERIFY(!ctx.frame.has_value());
        QCOMPARE(doc->history().count(), 4); // no separate finish entry
    }

    void cloneStampAndRecolor() {
        const ToolRegistry registry = ToolRegistry::createDefault();
        auto doc = zen::core::Document::createBlank({100, 100});
        auto& surface = doc->layer(0).surface;
        const auto red = zen::core::ColorBgra::fromRgba(255, 0, 0);
        for (int y = 10; y < 20; ++y) {
            for (int x = 10; x < 20; ++x) {
                surface.setPixel(x, y, red);
            }
        }
        FakeContext ctx;
        ctx.doc = doc.get();
        ctx.toolSettings.brushWidth = 4;
        ctx.toolSettings.hardness = 100;

        Tool* clone = registry.byId("clone-stamp");
        QVERIFY(clone);
        clone->activate(ctx);
        // nothing happens without a source
        clone->pointerDown(ctx, at(60, 60));
        clone->pointerUp(ctx, at(60, 60));
        QCOMPARE(doc->history().count(), 0);
        PointerEvent src = at(15, 15);
        src.modifiers.ctrl = true;
        clone->pointerDown(ctx, src);
        clone->pointerUp(ctx, src);
        clone->pointerDown(ctx, at(65, 65));
        clone->pointerMove(ctx, at(66, 65));
        clone->pointerUp(ctx, at(66, 65));
        QCOMPARE(surface.pixel(65, 65), red);
        QCOMPARE(QString::fromStdString(doc->history().item(0).name()), QStringLiteral("Clone Stamp"));
        // a further stroke keeps the offset (50, 50): source (35, 35) is white
        clone->pointerDown(ctx, at(85, 85));
        clone->pointerUp(ctx, at(85, 85));
        QCOMPARE(surface.pixel(85, 85), zen::core::ColorBgra::white());
        clone->deactivate(ctx);

        Tool* recolor = registry.byId("recolor");
        QVERIFY(recolor);
        ctx.primary = zen::core::ColorBgra::fromRgba(0, 0, 255);
        recolor->activate(ctx);
        ctx.toolSettings.brushWidth = 30;
        recolor->pointerDown(ctx, at(15, 15)); // sample: red
        recolor->pointerUp(ctx, at(15, 15));
        QCOMPARE(surface.pixel(15, 15), zen::core::ColorBgra::fromRgba(0, 0, 255));
        QCOMPARE(surface.pixel(25, 15), zen::core::ColorBgra::white()); // white is not similar
        QCOMPARE(QString::fromStdString(doc->history().item(doc->history().count() - 1).name()), QStringLiteral("Recolor"));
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

    // --- Painting tools -----------------------------------------------------------------------

    void brushStrokeIsUndoable() {
        auto doc = zen::core::Document::createBlank({100, 100});
        FakeContext ctx;
        ctx.doc = doc.get();
        ctx.toolSettings.brushWidth = 10;
        ctx.toolSettings.hardness = 100;
        const ToolRegistry registry = ToolRegistry::createDefault();
        Tool* brush = registry.byId("paintbrush");
        brush->pointerDown(ctx, at(20, 50.3));
        brush->pointerMove(ctx, at(80, 50.3));
        brush->pointerUp(ctx, at(80, 50.3));
        const auto& s = doc->layer(0).surface;
        QCOMPARE(s.pixel(50, 50), zen::core::ColorBgra::black());
        QCOMPARE(s.pixel(50, 40), zen::core::ColorBgra::white()); // outside the radius
        QVERIFY(s.pixel(50, 45).r < 255 && s.pixel(50, 45).r > 0); // antialiased edge
        QCOMPARE(doc->history().count(), 1);
        QCOMPARE(QString::fromStdString(doc->history().item(0).name()), QStringLiteral("Paintbrush"));
        doc->undo();
        QCOMPARE(doc->layer(0).surface.pixel(50, 50), zen::core::ColorBgra::white());
    }

    void penPressureScalesBrushWidth() {
        auto doc = zen::core::Document::createBlank({100, 100});
        FakeContext ctx;
        ctx.doc = doc.get();
        ctx.toolSettings.brushWidth = 20;
        ctx.toolSettings.hardness = 100;
        const ToolRegistry registry = ToolRegistry::createDefault();
        Tool* brush = registry.byId("paintbrush");
        auto light = [](double x, double y) {
            PointerEvent e = at(x, y);
            e.pressure = 0.25;
            return e;
        };
        brush->pointerDown(ctx, light(20, 30.5));
        brush->pointerMove(ctx, light(80, 30.5));
        brush->pointerUp(ctx, light(80, 30.5));
        brush->pointerDown(ctx, at(20, 70.5));
        brush->pointerMove(ctx, at(80, 70.5));
        brush->pointerUp(ctx, at(80, 70.5));
        const auto& s = doc->layer(0).surface;
        auto inked = [&](int y0, int y1) {
            int n = 0;
            for (int y = y0; y < y1; ++y) {
                n += s.pixel(50, y).r < 128 ? 1 : 0;
            }
            return n;
        };
        const int lightWidth = inked(10, 50); // 20 px × 0.25 (± antialiasing)
        const int fullWidth = inked(55, 90);  // mouse: full width
        QVERIFY2(lightWidth >= 4 && lightWidth <= 6, qPrintable(QString::number(lightWidth)));
        QVERIFY2(fullWidth >= 19 && fullWidth <= 21, qPrintable(QString::number(fullWidth)));
    }

    void overlappingStrokeDoesNotAccumulate() {
        auto doc = zen::core::Document::createBlank({60, 60});
        FakeContext ctx;
        ctx.doc = doc.get();
        ctx.primary = zen::core::ColorBgra::fromRgba(0, 0, 0, 128);
        ctx.toolSettings.brushWidth = 8;
        const ToolRegistry registry = ToolRegistry::createDefault();
        Tool* brush = registry.byId("paintbrush");
        brush->pointerDown(ctx, at(10, 30));
        brush->pointerMove(ctx, at(50, 30));
        brush->pointerMove(ctx, at(10, 30)); // back over the same spot
        brush->pointerUp(ctx, at(10, 30));
        QCOMPARE(int(doc->layer(0).surface.pixel(30, 30).r), 127); // 50 % once, not 75 %
    }

    void rightButtonUsesSecondary() {
        auto doc = zen::core::Document::createBlank({20, 20});
        FakeContext ctx;
        ctx.doc = doc.get();
        ctx.secondary = zen::core::ColorBgra::fromRgba(255, 0, 0);
        const ToolRegistry registry = ToolRegistry::createDefault();
        Tool* pencil = registry.byId("pencil");
        pencil->pointerDown(ctx, at(5.5, 5.5, PointerButton::Right));
        pencil->pointerMove(ctx, at(9.5, 5.5, PointerButton::Right));
        pencil->pointerUp(ctx, at(9.5, 5.5, PointerButton::Right));
        for (int x = 5; x <= 9; ++x) {
            QCOMPARE(doc->layer(0).surface.pixel(x, 5), ctx.secondary);
        }
        QCOMPARE(doc->layer(0).surface.pixel(5, 6), zen::core::ColorBgra::white());
    }

    void eraserAndCancel() {
        auto doc = zen::core::Document::createBlank({40, 40});
        FakeContext ctx;
        ctx.doc = doc.get();
        ctx.toolSettings.brushWidth = 6;
        ctx.toolSettings.hardness = 100;
        const ToolRegistry registry = ToolRegistry::createDefault();
        Tool* eraser = registry.byId("eraser");
        eraser->pointerDown(ctx, at(20, 20));
        QCOMPARE(int(doc->layer(0).surface.pixel(20, 20).a), 0);
        eraser->cancel(ctx); // Esc in the middle of the stroke
        QCOMPARE(doc->layer(0).surface.pixel(20, 20), zen::core::ColorBgra::white());
        QCOMPARE(doc->history().count(), 0);
    }

    void bucketContiguousAndGlobal() {
        auto doc = zen::core::Document::createBlank({30, 10});
        auto& s = doc->layer(0).surface;
        for (int y = 0; y < 10; ++y) {
            s.setPixel(15, y, zen::core::ColorBgra::black()); // dividing line
        }
        FakeContext ctx;
        ctx.doc = doc.get();
        ctx.primary = zen::core::ColorBgra::fromRgba(0, 255, 0);
        ctx.toolSettings.tolerance = 0;
        const ToolRegistry registry = ToolRegistry::createDefault();
        Tool* bucket = registry.byId("paint-bucket");
        bucket->pointerDown(ctx, at(2, 2));
        QCOMPARE(s.pixel(14, 9), ctx.primary);
        QCOMPARE(s.pixel(16, 0), zen::core::ColorBgra::white()); // behind the line
        QCOMPARE(s.pixel(15, 0), zen::core::ColorBgra::black());

        ctx.toolSettings.floodMode = zen::core::FloodMode::Global;
        ctx.primary = zen::core::ColorBgra::fromRgba(0, 0, 255);
        bucket->pointerDown(ctx, at(20, 2)); // all white pixels
        QCOMPARE(s.pixel(29, 9), ctx.primary);
        QCOMPARE(s.pixel(0, 0), zen::core::ColorBgra::fromRgba(0, 255, 0));
        QCOMPARE(doc->history().count(), 2);
    }

    void pickerAverages() {
        auto doc = zen::core::Document::createBlank({10, 10}, zen::core::ColorBgra::black());
        doc->layer(0).surface.setPixel(5, 5, zen::core::ColorBgra::white());
        FakeContext ctx;
        ctx.doc = doc.get();
        const ToolRegistry registry = ToolRegistry::createDefault();
        Tool* picker = registry.byId("color-picker");
        picker->pointerDown(ctx, at(5.5, 5.5));
        picker->pointerUp(ctx, at(5.5, 5.5));
        QCOMPARE(ctx.primary, zen::core::ColorBgra::white());
        ctx.toolSettings.pickerSize = 3;
        picker->pointerDown(ctx, at(5.5, 5.5, PointerButton::Right));
        picker->pointerUp(ctx, at(5.5, 5.5, PointerButton::Right));
        QCOMPARE(int(ctx.secondary.r), 28); // 255 / 9
    }

    // --- Selection tools ----------------------------------------------------------------------

    static PointerEvent mod(PointerEvent e, bool ctrl, bool shift = false, bool alt = false) {
        e.modifiers.ctrl = ctrl;
        e.modifiers.shift = shift;
        e.modifiers.alt = alt;
        return e;
    }

    void rectangleSelectAndModes() {
        auto doc = zen::core::Document::createBlank({100, 100});
        FakeContext ctx;
        ctx.doc = doc.get();
        const ToolRegistry registry = ToolRegistry::createDefault();
        Tool* rect = registry.byId("rectangle-select");
        rect->pointerDown(ctx, at(10.2, 10.4));
        rect->pointerMove(ctx, at(30, 20));
        QCOMPARE(doc->selection().bounds().width, 20); // live preview while dragging
        rect->pointerUp(ctx, at(30, 20));
        QCOMPARE(doc->selection(), zen::core::Selection::fromRect({10, 10, 20, 10}));
        QCOMPARE(doc->history().count(), 1);
        QCOMPARE(QString::fromStdString(doc->history().item(0).name()), QStringLiteral("Rectangle Select"));

        // Ctrl = add
        rect->pointerDown(ctx, mod(at(50, 50), true));
        rect->pointerMove(ctx, mod(at(60, 60), true));
        rect->pointerUp(ctx, mod(at(60, 60), true));
        QVERIFY(doc->selection().contains(15, 15) && doc->selection().contains(55, 55));

        // right-click = exclude
        rect->pointerDown(ctx, at(0, 0, PointerButton::Right));
        rect->pointerMove(ctx, at(20, 100, PointerButton::Right));
        rect->pointerUp(ctx, at(20, 100, PointerButton::Right));
        QVERIFY(!doc->selection().contains(15, 15) && doc->selection().contains(25, 15));

        // Shift = square (deselect first, otherwise you grab the handle at 0,0)
        zen::core::deselect(*doc);
        rect->pointerDown(ctx, at(0, 0));
        rect->pointerMove(ctx, mod(at(30, 10), false, true));
        rect->pointerUp(ctx, mod(at(30, 10), false, true));
        QCOMPARE(doc->selection().bounds(), (zen::core::Rect{0, 0, 30, 30}));

        // Esc while dragging restores the previous selection
        const int before = doc->history().count();
        rect->pointerDown(ctx, at(70, 70));
        rect->pointerMove(ctx, at(90, 90));
        rect->cancel(ctx);
        QCOMPARE(doc->selection().bounds(), (zen::core::Rect{0, 0, 30, 30}));
        QCOMPARE(doc->history().count(), before);

        // Click without dragging deselects
        rect->pointerDown(ctx, at(50, 50));
        rect->pointerUp(ctx, at(50, 50));
        QVERIFY(doc->selection().isEmpty());
        QCOMPARE(QString::fromStdString(doc->history().item(doc->history().count() - 1).name()),
                 QStringLiteral("Deselect All"));
        doc->undo();
        QCOMPARE(doc->selection().bounds(), (zen::core::Rect{0, 0, 30, 30}));
    }

    void ellipseAndLasso() {
        auto doc = zen::core::Document::createBlank({100, 100});
        FakeContext ctx;
        ctx.doc = doc.get();
        const ToolRegistry registry = ToolRegistry::createDefault();
        Tool* ellipse = registry.byId("ellipse-select");
        ellipse->pointerDown(ctx, at(0, 0));
        ellipse->pointerMove(ctx, at(40, 20));
        ellipse->pointerUp(ctx, at(40, 20));
        QVERIFY(doc->selection().contains(20, 10) && !doc->selection().contains(1, 1));

        Tool* lasso = registry.byId("lasso-select");
        lasso->pointerDown(ctx, at(50, 50));
        lasso->pointerMove(ctx, at(90, 50));
        lasso->pointerMove(ctx, at(90, 90));
        lasso->pointerUp(ctx, at(90, 90));
        QVERIFY(doc->selection().contains(85, 60) && !doc->selection().contains(55, 85));
        QVERIFY(!doc->selection().contains(20, 10)); // replace
    }

    void magicWandSelectsRegion() {
        auto doc = zen::core::Document::createBlank({30, 10});
        for (int y = 0; y < 10; ++y) {
            doc->layer(0).surface.setPixel(15, y, zen::core::ColorBgra::black());
        }
        FakeContext ctx;
        ctx.doc = doc.get();
        ctx.toolSettings.tolerance = 0;
        const ToolRegistry registry = ToolRegistry::createDefault();
        Tool* wand = registry.byId("magic-wand");
        wand->pointerDown(ctx, at(2, 2));
        QCOMPARE(doc->selection().bounds(), (zen::core::Rect{0, 0, 15, 10}));
        wand->pointerDown(ctx, mod(at(20, 2), true)); // Ctrl: add the right area
        QVERIFY(doc->selection().contains(20, 2) && !doc->selection().contains(15, 2));

        // Paintbrush paints only inside the selection, paint bucket fills only inside the selection
        Tool* bucket = registry.byId("paint-bucket");
        doc->setSelection(zen::core::Selection::fromRect({0, 0, 5, 10}));
        ctx.primary = zen::core::ColorBgra::fromRgba(255, 0, 0);
        bucket->pointerDown(ctx, at(2, 2));
        QCOMPARE(doc->layer(0).surface.pixel(4, 4), ctx.primary);
        QCOMPARE(doc->layer(0).surface.pixel(5, 4), zen::core::ColorBgra::white());
    }

    void moveSelectionAndPixels() {
        auto doc = zen::core::Document::createBlank({50, 50});
        auto& surface = doc->layer(0).surface;
        for (int y = 10; y < 20; ++y) {
            for (int x = 10; x < 20; ++x) {
                surface.setPixel(x, y, zen::core::ColorBgra::black());
            }
        }
        FakeContext ctx;
        ctx.doc = doc.get();
        ctx.m_scale = 4; // handle hit radius: 7 screen pixels = 1.75 image pixels
        const ToolRegistry registry = ToolRegistry::createDefault();
        doc->setSelection(zen::core::Selection::fromRect({10, 10, 10, 10}));

        Tool* moveSel = registry.byId("move-selection");
        moveSel->pointerDown(ctx, at(15, 15));
        moveSel->pointerMove(ctx, at(20, 15));
        moveSel->pointerUp(ctx, at(20, 15));
        QCOMPARE(doc->selection().bounds(), (zen::core::Rect{15, 10, 10, 10}));
        QCOMPARE(surface.pixel(10, 10), zen::core::ColorBgra::black()); // pixels stay
        doc->undo();
        QCOMPARE(doc->selection().bounds(), (zen::core::Rect{10, 10, 10, 10}));

        Tool* movePix = registry.byId("move-pixels");
        const int historyBefore = doc->history().position();
        movePix->pointerDown(ctx, at(15, 15));
        movePix->pointerMove(ctx, at(20, 20));
        movePix->pointerMove(ctx, at(25, 30));
        movePix->pointerUp(ctx, at(25, 30));
        QCOMPARE(int(surface.pixel(10, 10).a), 0);                   // old spot transparent
        QCOMPARE(surface.pixel(20, 25), zen::core::ColorBgra::black()); // new spot
        QCOMPARE(surface.pixel(29, 29), zen::core::ColorBgra::black());
        QCOMPARE(surface.pixel(30, 30), zen::core::ColorBgra::white());
        QCOMPARE(doc->selection().bounds(), (zen::core::Rect{20, 25, 10, 10}));
        QCOMPARE(doc->history().position(), historyBefore + 1);
        doc->undo(); // one step for pixels and selection
        QCOMPARE(surface.pixel(10, 10), zen::core::ColorBgra::black());
        QCOMPARE(surface.pixel(25, 30), zen::core::ColorBgra::white());
        QCOMPARE(doc->selection().bounds(), (zen::core::Rect{10, 10, 10, 10}));

        // Click without moving changes nothing; Esc cancels
        movePix->pointerDown(ctx, at(15, 15));
        movePix->pointerUp(ctx, at(15, 15));
        movePix->pointerDown(ctx, at(15, 15));
        movePix->pointerMove(ctx, at(30, 30));
        movePix->cancel(ctx);
        QCOMPARE(surface.pixel(10, 10), zen::core::ColorBgra::black());
        QCOMPARE(doc->history().position(), historyBefore);
    }

    void movePixelsScaleAndRotate() {
        auto doc = zen::core::Document::createBlank({60, 60});
        auto& surface = doc->layer(0).surface;
        for (int y = 10; y < 20; ++y) {
            for (int x = 10; x < 30; ++x) {
                surface.setPixel(x, y, zen::core::ColorBgra::black());
            }
        }
        FakeContext ctx;
        ctx.doc = doc.get();
        ctx.m_scale = 4;
        ctx.settings().interpolation = zen::core::Interpolation::NearestNeighbor;
        const ToolRegistry registry = ToolRegistry::createDefault();
        doc->setSelection(zen::core::Selection::fromRect({10, 10, 20, 10}));
        Tool* movePix = registry.byId("move-pixels");
        movePix->activate(ctx);
        QVERIFY(ctx.frame.has_value()); // frame with handles around the selection
        QCOMPARE(ctx.frame->corners[2], (zen::core::PointF{30, 20}));

        // Drag the bottom-right handle to double size
        movePix->pointerDown(ctx, at(30, 20));
        movePix->pointerMove(ctx, at(50, 30));
        movePix->pointerUp(ctx, at(50, 30));
        QCOMPARE(doc->selection().bounds(), (zen::core::Rect{10, 10, 40, 20}));
        QCOMPARE(surface.pixel(49, 29), zen::core::ColorBgra::black());
        QCOMPARE(surface.pixel(50, 30), zen::core::ColorBgra::white());
        QCOMPARE(ctx.frame->corners[2], (zen::core::PointF{50, 30}));
        const int afterScale = doc->history().position();

        // Right-dragging rotates around the center (30, 20): quarter turn snapped with Shift
        movePix->pointerDown(ctx, at(50, 20, PointerButton::Right));
        movePix->pointerMove(ctx, mod(at(30.5, 40, PointerButton::Right), false, true));
        movePix->pointerUp(ctx, at(30.5, 40, PointerButton::Right));
        QCOMPARE(doc->history().position(), afterScale + 1);
        QCOMPARE(doc->selection().bounds(), (zen::core::Rect{20, 0, 20, 40}));
        QCOMPARE(surface.pixel(25, 5), zen::core::ColorBgra::black());
        QCOMPARE(surface.pixel(10, 15), zen::core::ColorBgra::transparent()); // black before, now empty

        // Undo: rotation gone, scaling stays; afterwards a new lift starts
        doc->undo();
        QCOMPARE(doc->selection().bounds(), (zen::core::Rect{10, 10, 40, 20}));
        QCOMPARE(surface.pixel(49, 29), zen::core::ColorBgra::black());
        movePix->pointerDown(ctx, at(20, 25));
        movePix->pointerMove(ctx, at(21, 25));
        movePix->pointerUp(ctx, at(21, 25));
        QCOMPARE(doc->selection().bounds(), (zen::core::Rect{11, 10, 40, 20}));
        QCOMPARE(surface.pixel(10, 15), zen::core::ColorBgra::transparent());
        QCOMPARE(surface.pixel(50, 29), zen::core::ColorBgra::black());

        // Finishing drops the pixels; another drag lifts them again
        QVERIFY(movePix->commit(ctx));
        QCOMPARE(ctx.frame->corners[0], (zen::core::PointF{11, 10}));
    }

    void rectangleSelectHandles() {
        auto doc = zen::core::Document::createBlank({100, 100});
        FakeContext ctx;
        ctx.doc = doc.get();
        ctx.m_scale = 2;
        const ToolRegistry registry = ToolRegistry::createDefault();
        Tool* rect = registry.byId("rectangle-select");
        rect->activate(ctx);
        rect->pointerDown(ctx, at(10, 10));
        rect->pointerMove(ctx, at(40, 30));
        rect->pointerUp(ctx, at(40, 30));
        QVERIFY(ctx.frame.has_value());
        // Drag the right edge outward
        rect->pointerDown(ctx, at(40, 20));
        rect->pointerMove(ctx, at(60, 22));
        rect->pointerUp(ctx, at(60, 22));
        QCOMPARE(doc->selection(), zen::core::Selection::fromRect({10, 10, 50, 20}));
        QCOMPARE(doc->history().count(), 2);
        // Dragged past the opposite edge: gets flipped instead of negative
        rect->pointerDown(ctx, at(60, 20));
        rect->pointerMove(ctx, at(0, 20));
        rect->pointerUp(ctx, at(0, 20));
        QCOMPARE(doc->selection(), zen::core::Selection::fromRect({0, 10, 10, 20}));
        // After undo there are no handles left for the old shape
        doc->undo();
        doc->undo();
        rect->documentChanged(ctx);
        QVERIFY(!ctx.frame.has_value());
    }
};

QTEST_APPLESS_MAIN(TestTools)
#include "tst_tools.moc"
