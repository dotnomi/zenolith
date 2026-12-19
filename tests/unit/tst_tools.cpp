// SPDX-License-Identifier: GPL-3.0-or-later
// Tests for the tool catalog, registry and zoom levels.
#include <zen/core/Transform.h>
#include <zen/core/Hatch.h>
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
    void requestTool(const std::string& id) override { requestedTools.push_back(id); }

    std::vector<std::string> requestedTools;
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
    void setCursor(CursorShape shape) override { cursor = shape; }
    CursorShape cursor = CursorShape::Arrow;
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

    void shapesSnapAndSquareResize() {
        // Shapes snap to the pixel grid; Shift while resizing keeps the shape square
        const ToolRegistry registry = ToolRegistry::createDefault();
        Tool* tool = registry.byId("shapes");
        auto doc = zen::core::Document::createBlank({200, 200});
        FakeContext ctx;
        ctx.doc = doc.get();
        tool->activate(ctx);
        auto corners = [&] { return ctx.frame->corners; };
        auto onGrid = [&] {
            for (const auto& c : corners()) {
                if (c.x != std::round(c.x) || c.y != std::round(c.y)) {
                    return false;
                }
            }
            return true;
        };
        tool->pointerDown(ctx, at(10.3, 10.6));
        tool->pointerMove(ctx, at(50.7, 30.2));
        tool->pointerUp(ctx, at(50.7, 30.2));
        QVERIFY(onGrid());
        QCOMPARE(corners()[0].x, 10.0);
        QCOMPARE(corners()[2].y, 30.0);
        tool->pointerDown(ctx, at(30, 20)); // move by 3.4 / 1.6 → 3 / 2
        tool->pointerMove(ctx, at(33.4, 21.6));
        tool->pointerUp(ctx, at(33.4, 21.6));
        QVERIFY(onGrid());
        QCOMPARE(corners()[0].x, 13.0);
        QCOMPARE(corners()[0].y, 13.0); // 11 + 2
        // Bottom-right corner (54, 32) with Shift: square, top left stays
        tool->pointerDown(ctx, at(54, 32));
        tool->pointerMove(ctx, mod(at(70.4, 40.2), false, true));
        tool->pointerUp(ctx, mod(at(70.4, 40.2), false, true));
        auto c = corners();
        QCOMPARE(c[0].x, 13.0);
        QCOMPARE(c[0].y, 13.0);
        QCOMPARE(c[2].x - c[0].x, c[2].y - c[0].y);
        QCOMPARE(c[2].x - c[0].x, 57.0); // max(70 − 13, 40 − 13)
        // right edge with Shift: height follows the width
        tool->pointerDown(ctx, at(70, (c[0].y + c[2].y) / 2));
        tool->pointerMove(ctx, mod(at(60, 40), false, true));
        tool->pointerUp(ctx, mod(at(60, 40), false, true));
        c = corners();
        QCOMPARE(c[2].x - c[0].x, 47.0);
        QCOMPARE(c[2].y - c[0].y, 47.0);
        QVERIFY(onGrid());
        tool->commit(ctx);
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
        QCOMPARE(doc->history().count(), 3); // Paint Bucket, Finish Paint Bucket, Paint Bucket
        QCOMPARE(doc->history().item(1).name(), std::string("Finish Paint Bucket"));
    }

    void bucketStaysEditable() {
        // As in the original 5.2: options and the origin still apply after filling until it is finished.
        auto doc = zen::core::Document::createBlank({30, 10});
        auto& s = doc->layer(0).surface;
        for (int y = 0; y < 10; ++y) {
            s.setPixel(15, y, zen::core::ColorBgra::fromRgba(200, 200, 200)); // light dividing line
        }
        FakeContext ctx;
        ctx.doc = doc.get();
        ctx.primary = zen::core::ColorBgra::fromRgba(255, 0, 0);
        ctx.toolSettings.tolerance = 0;
        const ToolRegistry registry = ToolRegistry::createDefault();
        Tool* bucket = registry.byId("paint-bucket");
        bucket->pointerDown(ctx, at(2, 2));
        bucket->pointerUp(ctx, at(2, 2));
        QCOMPARE(s.pixel(20, 2), zen::core::ColorBgra::white());

        ctx.toolSettings.tolerance = 40; // line is now within the tolerance
        bucket->settingsChanged(ctx);
        QCOMPARE(s.pixel(15, 2), ctx.primary);
        QCOMPARE(s.pixel(20, 2), ctx.primary);
        ctx.toolSettings.tolerance = 0;
        bucket->settingsChanged(ctx);
        QCOMPARE(s.pixel(20, 2), zen::core::ColorBgra::white());
        QCOMPARE(s.pixel(2, 2), ctx.primary);

        ctx.primary = zen::core::ColorBgra::fromRgba(0, 0, 255); // color applies afterwards too
        bucket->settingsChanged(ctx);
        QCOMPARE(s.pixel(2, 2), ctx.primary);

        // Drag the handle to the other side: the left half turns white again
        bucket->pointerDown(ctx, at(2.5, 2.5));
        bucket->pointerMove(ctx, at(22.5, 2.5));
        bucket->pointerUp(ctx, at(22.5, 2.5));
        QCOMPARE(s.pixel(2, 2), zen::core::ColorBgra::white());
        QCOMPARE(s.pixel(22, 2), ctx.primary);
        const auto name = [&](int fromEnd) { return doc->history().item(doc->history().count() - fromEnd).name(); };
        QCOMPARE(name(1), std::string("Move Origin"));
        QCOMPARE(name(2), std::string("Change Color"));
        QCOMPARE(name(3), std::string("Change Tolerance"));
        QVERIFY(bucket->commit(ctx));
        QCOMPARE(name(1), std::string("Finish Paint Bucket"));
        const int steps = doc->history().count();
        bucket->settingsChanged(ctx); // finished: nothing more
        QCOMPARE(doc->history().count(), steps);
    }

    void bucketHatchFill() {
        // OPT-04: patterns as in the original 5.2 (read off black on white): foreground = primary color,
        // background = secondary color, pattern origin = image origin.
        auto doc = zen::core::Document::createBlank({32, 16});
        auto& s = doc->layer(0).surface;
        FakeContext ctx;
        ctx.doc = doc.get();
        ctx.primary = zen::core::ColorBgra::black();
        ctx.secondary = zen::core::ColorBgra::white();
        ctx.toolSettings.tolerance = 0;
        const ToolRegistry registry = ToolRegistry::createDefault();
        Tool* bucket = registry.byId("paint-bucket");
        const auto gray = [](int v) { return zen::core::ColorBgra::fromRgba(std::uint8_t(v), std::uint8_t(v), std::uint8_t(v)); };

        ctx.toolSettings.fillHatch = 1; // Horizontal: only row 0 of 8
        bucket->pointerDown(ctx, at(3, 3));
        QCOMPARE(s.pixel(5, 0), gray(0));
        QCOMPARE(s.pixel(5, 8), gray(0));
        QCOMPARE(s.pixel(5, 1), gray(255));
        doc->history().undo(*doc);

        ctx.toolSettings.fillHatch = 3; // descending diagonals, antialiased in the original
        bucket->pointerDown(ctx, at(3, 3));
        QCOMPARE(s.pixel(7, 0), gray(22));
        QCOMPARE(s.pixel(0, 0), gray(191));
        QCOMPARE(s.pixel(0, 1), gray(22)); // core of the diagonal
        QCOMPARE(s.pixel(3, 0), gray(255));
        doc->history().undo(*doc);

        ctx.toolSettings.fillHatch = 50; // checkerboard (small)
        ctx.primary = zen::core::ColorBgra::fromRgba(255, 0, 0);
        ctx.secondary = zen::core::ColorBgra::fromRgba(0, 0, 255);
        bucket->pointerDown(ctx, at(3, 3));
        QCOMPARE(s.pixel(0, 0), ctx.secondary); // 2 × 2 squares, starts with the background
        QCOMPARE(s.pixel(2, 0), ctx.primary);
        QCOMPARE(s.pixel(0, 1), ctx.primary);
        QCOMPARE(s.pixel(8, 0), ctx.secondary);
        QCOMPARE(zen::core::hatchName(53), "Solid Diamond");
    }

    void brushSpacing() {
        // "Spacing" 100 %: single dabs spaced at the brush size; 15 %: continuous stroke.
        auto run = [](int spacing) {
            auto doc = zen::core::Document::createBlank({80, 20});
            FakeContext ctx;
            ctx.doc = doc.get();
            ctx.toolSettings.brushWidth = 6;
            ctx.toolSettings.hardness = 100;
            ctx.toolSettings.brushSpacing = spacing;
            const ToolRegistry registry = ToolRegistry::createDefault();
            Tool* brush = registry.byId("paintbrush");
            brush->pointerDown(ctx, at(10.5, 10.5));
            brush->pointerMove(ctx, at(40.5, 10.5));
            brush->pointerMove(ctx, at(70.5, 10.5));
            brush->pointerUp(ctx, at(70.5, 10.5));
            return doc;
        };
        const auto dotted = run(100);
        const auto& d = dotted->layer(0).surface;
        QCOMPARE(d.pixel(10, 10), zen::core::ColorBgra::black()); // dabs at 10.5 / 16.5 / 22.5 …
        QCOMPARE(d.pixel(16, 10), zen::core::ColorBgra::black());
        // At 100 % the dabs only touch: next to the center line a gap remains between them
        QCOMPARE(d.pixel(13, 8), zen::core::ColorBgra::white());
        QCOMPARE(d.pixel(43, 8), zen::core::ColorBgra::white());
        const auto solid = run(15);
        for (int x = 10; x <= 70; ++x) {
            QCOMPARE(solid->layer(0).surface.pixel(x, 10), zen::core::ColorBgra::black());
            QCOMPARE(solid->layer(0).surface.pixel(x, 8), zen::core::ColorBgra::black());
        }
    }

    void selectionSizeModes() {
        // Rectangle select "Fixed Size" and "Fixed Ratio" (original 5.2)
        auto doc = zen::core::Document::createBlank({200, 200});
        FakeContext ctx;
        ctx.doc = doc.get();
        const ToolRegistry registry = ToolRegistry::createDefault();
        Tool* rect = registry.byId("rectangle-select");
        ctx.toolSettings.selectionSize = SelectionSize::FixedSize;
        ctx.toolSettings.selectionWidth = 40;
        ctx.toolSettings.selectionHeight = 30;
        rect->pointerDown(ctx, at(10, 10));
        rect->pointerUp(ctx, at(10, 10)); // one click is enough
        QCOMPARE(doc->selection().bounds(), (zen::core::Rect{10, 10, 40, 30}));
        zen::core::deselect(*doc);
        rect->pointerDown(ctx, at(100, 100));
        rect->pointerMove(ctx, at(90, 95)); // toward the top left
        rect->pointerUp(ctx, at(90, 95));
        QCOMPARE(doc->selection().bounds(), (zen::core::Rect{60, 70, 40, 30}));
        zen::core::deselect(*doc);
        ctx.toolSettings.selectionSize = SelectionSize::FixedRatio;
        ctx.toolSettings.selectionWidth = 4;
        ctx.toolSettings.selectionHeight = 3;
        rect->pointerDown(ctx, at(0, 0));
        rect->pointerMove(ctx, at(80, 10));
        rect->pointerUp(ctx, at(80, 10));
        QCOMPARE(doc->selection().bounds(), (zen::core::Rect{0, 0, 80, 60}));
        // Lasso has no size constraint: a click selects nothing
        zen::core::deselect(*doc);
        ctx.toolSettings.selectionSize = SelectionSize::FixedSize;
        Tool* lasso = registry.byId("lasso-select");
        lasso->pointerDown(ctx, at(5, 5));
        lasso->pointerUp(ctx, at(5, 5));
        QVERIFY(doc->selection().isEmpty());
    }

    void pressureAndEraserOptions() {
        // Pen pressure off: full width despite low pressure
        auto run = [](bool pressure) {
            auto doc = zen::core::Document::createBlank({40, 20});
            FakeContext ctx;
            ctx.doc = doc.get();
            ctx.toolSettings.brushWidth = 10;
            ctx.toolSettings.hardness = 100;
            ctx.toolSettings.pressure = pressure;
            const ToolRegistry registry = ToolRegistry::createDefault();
            Tool* brush = registry.byId("paintbrush");
            PointerEvent e = at(20.5, 10.5);
            e.pressure = 0.2;
            brush->pointerDown(ctx, e);
            brush->pointerUp(ctx, e);
            return doc->layer(0).surface.pixel(24, 10);
        };
        QCOMPARE(run(true), zen::core::ColorBgra::white()); // 2 px wide
        QCOMPARE(run(false), zen::core::ColorBgra::black());

        // Eraser with fill pattern (hatch 1: rows 0 and 8) erases only the pattern dots
        auto doc = zen::core::Document::createBlank({20, 20});
        FakeContext ctx;
        ctx.doc = doc.get();
        ctx.toolSettings.brushWidth = 30;
        ctx.toolSettings.hardness = 100;
        ctx.toolSettings.fillHatch = 1;
        const ToolRegistry registry = ToolRegistry::createDefault();
        Tool* eraser = registry.byId("eraser");
        eraser->pointerDown(ctx, at(10, 10));
        eraser->pointerUp(ctx, at(10, 10));
        QCOMPARE(int(doc->layer(0).surface.pixel(5, 8).a), 0);
        QCOMPARE(int(doc->layer(0).surface.pixel(5, 5).a), 255);
    }

    void moveSnapsToPixelGrid() {
        // Moving and scaling snap to whole pixels (also after scaling)
        auto doc = zen::core::Document::createBlank({100, 100});
        zen::core::changeSelection(*doc, zen::core::Selection::fromRect({10, 10, 20, 20}), "Rectangle Select", "");
        FakeContext ctx;
        ctx.doc = doc.get();
        const ToolRegistry registry = ToolRegistry::createDefault();
        Tool* move = registry.byId("move-pixels");
        // Drag the bottom-right handle (30,30) to 41.3 / 37.6
        move->pointerDown(ctx, at(30, 30));
        move->pointerMove(ctx, at(41.3, 37.6));
        move->pointerUp(ctx, at(41.3, 37.6));
        QCOMPARE(doc->selection().bounds(), (zen::core::Rect{10, 10, 31, 28}));
        // then move by 5.4 / 2.7
        move->pointerDown(ctx, at(20, 20));
        move->pointerMove(ctx, at(25.4, 22.7));
        move->pointerUp(ctx, at(25.4, 22.7));
        QCOMPARE(doc->selection().bounds(), (zen::core::Rect{15, 13, 31, 28}));
        move->commit(ctx);
    }

    void moveSelectionStaysOnGrid() {
        // Move selection: only by whole pixels, also after a rotation; the frame stays on the grid
        auto doc = zen::core::Document::createBlank({200, 200});
        zen::core::changeSelection(*doc, zen::core::Selection::fromRect({50, 50, 40, 20}), "Rectangle Select", "");
        FakeContext ctx;
        ctx.doc = doc.get();
        const ToolRegistry registry = ToolRegistry::createDefault();
        Tool* move = registry.byId("move-selection");
        move->pointerDown(ctx, at(60, 60));
        move->pointerMove(ctx, at(63.4, 61.7));
        QVERIFY(ctx.frame);
        for (const auto& c : ctx.frame->corners) {
            QCOMPARE(c.x, std::round(c.x));
            QCOMPARE(c.y, std::round(c.y));
        }
        move->pointerUp(ctx, at(63.4, 61.7));
        QCOMPARE(doc->selection().bounds(), (zen::core::Rect{53, 52, 40, 20}));
        // rotate (Shift: 45°), then move: the offset stays integral
        move->pointerDown(ctx, at(108, 37)); // outside the top-right corner (93, 52): rotation zone
        move->pointerMove(ctx, mod(at(120, 75), false, true));
        move->pointerUp(ctx, mod(at(120, 75), false, true));
        const auto before = ctx.frame->corners;
        QVERIFY(std::abs(before[0].y - before[1].y) > 1); // actually rotated
        move->pointerDown(ctx, at(73, 62));
        move->pointerMove(ctx, at(78.6, 64.3));
        move->pointerUp(ctx, at(78.6, 64.3));
        const auto after = ctx.frame->corners;

        for (int i = 0; i < 4; ++i) {
            const double dx = after[std::size_t(i)].x - before[std::size_t(i)].x;
            const double dy = after[std::size_t(i)].y - before[std::size_t(i)].y;
            QCOMPARE(dx, std::round(dx));
            QCOMPARE(dy, std::round(dy));
        }
    }

    void moveRotatesOutsideCorners() {
        // Left-dragging just outside a corner rotates (original 5.2); Shift snaps in 45° steps
        auto doc = zen::core::Document::createBlank({100, 100});
        zen::core::changeSelection(*doc, zen::core::Selection::fromRect({40, 40, 20, 20}), "Rectangle Select", "");
        FakeContext ctx;
        ctx.doc = doc.get();
        const ToolRegistry registry = ToolRegistry::createDefault();
        Tool* move = registry.byId("move-pixels");
        move->pointerMove(ctx, at(65, 35)); // outside the top-right corner
        QCOMPARE(ctx.cursor, CursorShape::RotateNE); // opening points to the corner
        move->pointerMove(ctx, at(35, 65));
        QCOMPARE(ctx.cursor, CursorShape::RotateSW);
        move->pointerMove(ctx, at(50, 50));
        QCOMPARE(ctx.cursor, CursorShape::Move);
        // dragged from top right (angle −45°) to bottom right: rotated 90°, Shift keeps 90°
        move->pointerDown(ctx, at(65, 35));
        move->pointerMove(ctx, mod(at(66, 66), false, true));
        move->pointerUp(ctx, mod(at(66, 66), false, true));
        // Square rotated 90° around its center: same bounds, but not a pure move
        QCOMPARE(doc->selection().bounds(), (zen::core::Rect{40, 40, 20, 20}));
        QVERIFY(doc->history().count() >= 2);
        move->commit(ctx);
    }

    void moveGammaMode() {
        // Gamma mode when sampling: between black and white lies, gamma-corrected (linear 50 %),
        // ≈ 188, with gamma ignored ≈ 128
        zen::core::ImageBuffer img({2, 1}, zen::core::ColorBgra::black());
        img.at(1, 0) = zen::core::ColorBgra::white();
        const int linear = zen::core::sample(img, 1.0, 0.5, zen::core::Interpolation::Bilinear, true).r;
        const int plain = zen::core::sample(img, 1.0, 0.5, zen::core::Interpolation::Bilinear, false).r;
        QVERIFY2(linear > 180 && linear < 195, qPrintable(QString::number(linear)));
        QVERIFY2(plain > 120 && plain < 135, qPrintable(QString::number(plain)));
        QCOMPARE(ToolSettings().moveGammaCorrect, true);
    }

    void pickerAfterClick() {
        // Color picker "After click": keep tool / switch to previous / switch to pencil (original 5.2)
        auto doc = zen::core::Document::createBlank({4, 4});
        FakeContext ctx;
        ctx.doc = doc.get();
        const ToolRegistry registry = ToolRegistry::createDefault();
        Tool* picker = registry.byId("color-picker");
        picker->pointerDown(ctx, at(1, 1));
        picker->pointerUp(ctx, at(1, 1));
        QVERIFY(ctx.requestedTools.empty());
        ctx.toolSettings.pickerAfter = PickerAfter::PreviousTool;
        picker->pointerDown(ctx, at(1, 1));
        picker->pointerUp(ctx, at(1, 1));
        ctx.toolSettings.pickerAfter = PickerAfter::Pencil;
        picker->pointerDown(ctx, at(1, 1));
        picker->pointerUp(ctx, at(1, 1));
        QCOMPARE(ctx.requestedTools, (std::vector<std::string>{"", "pencil"}));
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
