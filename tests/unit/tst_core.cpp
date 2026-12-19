// SPDX-License-Identifier: GPL-3.0-or-later
// Tests for the image core: tiles, history, compositor, layer stack.
#include <zen/core/Compositor.h>
#include <zen/core/Document.h>
#include <zen/core/Clipboard.h>
#include <zen/core/ImageOperations.h>
#include <zen/core/Gradient.h>
#include <zen/core/RotateZoom.h>
#include <zen/core/Stroke.h>
#include <zen/core/LayerOperations.h>
#include <zen/core/Raster.h>
#include <zen/core/SelectionOperations.h>
#include <zen/core/TileDiffHistoryItem.h>
#include <zen/core/Transform.h>

#include <QTest>

#include <functional>
#include <numbers>

using namespace zen::core;

namespace {

constexpr ColorBgra kRed = ColorBgra::fromRgba(255, 0, 0, 255);
constexpr ColorBgra kBlue = ColorBgra::fromRgba(0, 0, 255, 255);

} // namespace

namespace zen::core {
// Readable output in QCOMPARE (found via ADL).
char* toString(const ColorBgra& c) {
    return qstrdup(QByteArray("BGRA(") + QByteArray::number(c.b) + ',' + QByteArray::number(c.g) + ',' +
                   QByteArray::number(c.r) + ',' + QByteArray::number(c.a) + ')');
}
char* toString(const Size& s) {
    return qstrdup(QByteArray::number(s.width) + 'x' + QByteArray::number(s.height));
}
char* toString(const Selection& s) {
    const Rect r = s.bounds();
    return qstrdup(QByteArray("Selection(") + QByteArray::number(r.x) + ',' + QByteArray::number(r.y) + ' ' +
                   QByteArray::number(r.width) + 'x' + QByteArray::number(r.height) + (s.isRectangle() ? " rect)" : ")"));
}
char* toString(const Point& p) { return qstrdup(QByteArray::number(p.x) + ',' + QByteArray::number(p.y)); }
char* toString(const Rect& r) {
    return qstrdup(QByteArray("Rect(") + QByteArray::number(r.x) + ',' + QByteArray::number(r.y) + ' ' +
                   QByteArray::number(r.width) + 'x' + QByteArray::number(r.height) + ')');
}
} // namespace zen::core

class TestCore : public QObject {
    Q_OBJECT

private slots:
    void remapMatchesPixelwiseTransform() {
        using namespace zen::core;
        const Size size{300, 517}; // not divisible by 256
        ImageBuffer buf(size);
        std::uint32_t seed = 7;
        for (auto& c : buf.pixels) {
            seed = seed * 1664525u + 1013904223u;
            c = ColorBgra{std::uint8_t(seed), std::uint8_t(seed >> 8), std::uint8_t(seed >> 16), std::uint8_t(seed >> 24)};
        }
        // One empty and one solid-color tile
        for (int y = 0; y < 256; ++y) {
            for (int x = 0; x < 256; ++x) {
                buf.at(x, y) = ColorBgra::transparent();
            }
        }
        for (int y = 256; y < 512; ++y) {
            for (int x = 0; x < 256; ++x) {
                buf.at(x, y) = ColorBgra::fromRgba(10, 20, 30);
            }
        }
        const TiledSurface src = surfaceFrom(buf);
        QVERIFY(src.isTileEmpty(0, 0));
        QVERIFY(&src.tileData(0, 1) != &src.tileData(1, 1)); // mixed tile stays separate
        const int w = size.width, h = size.height;
        struct Case {
            Remap op;
            Size out;
            std::function<Point(int, int)> map;
        };
        const Case cases[] = {
            {Remap::FlipHorizontal, {w, h}, [&](int x, int y) { return Point{w - 1 - x, y}; }},
            {Remap::FlipVertical, {w, h}, [&](int x, int y) { return Point{x, h - 1 - y}; }},
            {Remap::Rotate180, {w, h}, [&](int x, int y) { return Point{w - 1 - x, h - 1 - y}; }},
            {Remap::Rotate90, {h, w}, [&](int x, int y) { return Point{y, h - 1 - x}; }},
            {Remap::Rotate270, {h, w}, [&](int x, int y) { return Point{w - 1 - y, x}; }},
        };
        for (const Case& c : cases) {
            const TiledSurface out = remapSurface(src, c.op);
            QCOMPARE(out.size(), c.out);
            for (int y = 0; y < c.out.height; ++y) {
                for (int x = 0; x < c.out.width; ++x) {
                    const Point p = c.map(x, y);
                    if (out.pixel(x, y) != buf.at(p.x, p.y)) {
                        QFAIL(qPrintable(QStringLiteral("Op %1 at %2,%3").arg(int(c.op)).arg(x).arg(y)));
                    }
                }
            }
        }
        // 90° then 270° yields the original image
        const TiledSurface back = remapSurface(remapSurface(src, Remap::Rotate90), Remap::Rotate270);
        QVERIFY(readSurface(back).pixels == buf.pixels);
    }

    void uniformTilesAreShared() {
        using namespace zen::core;
        ImageBuffer buf({600, 600}, ColorBgra::fromRgba(200, 100, 50));
        const TiledSurface s = surfaceFrom(buf);
        QCOMPARE(&s.tileData(0, 0), &s.tileData(2, 2)); // one instance for all
        TiledSurface copy = s;
        copy.setPixel(5, 5, ColorBgra::black());           // writing copies only this tile
        QCOMPARE(s.pixel(5, 5), ColorBgra::fromRgba(200, 100, 50));
        QCOMPARE(copy.pixel(5, 300), ColorBgra::fromRgba(200, 100, 50));
        QCOMPARE(copy.pixel(5, 5), ColorBgra::black());
    }

    void surfaceTiling() {
        const TiledSurface s({600, 300});
        QCOMPARE(s.tilesX(), 3);
        QCOMPARE(s.tilesY(), 2);
        QCOMPARE(s.tileRect(2, 1), (Rect{512, 256, 88, 44}));
        QVERIFY(s.isTileEmpty(0, 0));
        QCOMPARE(s.pixel(599, 299), ColorBgra::transparent());
    }

    void surfaceFillSharesTiles() {
        TiledSurface s({600, 600});
        s.fill(kRed);
        QCOMPARE(s.tileAt(0), s.tileAt(5)); // one shared tile
        QCOMPARE(s.pixel(10, 10), kRed);
        s.fill(ColorBgra::transparent());
        QVERIFY(s.isTileEmpty(1, 1));
    }

    void surfaceCopyOnWrite() {
        TiledSurface s({300, 300});
        s.fill(kRed);
        const auto before = s.snapshot();
        s.setPixel(260, 5, kBlue); // tile (1, 0)
        QCOMPARE(s.pixel(260, 5), kBlue);
        QCOMPARE(before[1]->row(5)[4], kRed); // snapshot unchanged
        QCOMPARE(s.tileAt(0), before[0]);     // other tiles still shared
        QVERIFY(s.tileAt(1) != before[1]);
    }

    void surfaceReadWriteAcrossTiles() {
        TiledSurface s({700, 400});
        const Rect r{200, 200, 200, 100}; // spans four tiles
        std::vector<ColorBgra> src(static_cast<std::size_t>(r.width * r.height));
        for (int y = 0; y < r.height; ++y) {
            for (int x = 0; x < r.width; ++x) {
                src[static_cast<std::size_t>(y * r.width + x)] =
                    ColorBgra{static_cast<std::uint8_t>(x), static_cast<std::uint8_t>(y), 7, 255};
            }
        }
        s.writeRect(r, src.data(), r.width);
        std::vector<ColorBgra> dst(src.size());
        s.readRect(r, dst.data(), r.width);
        QVERIFY(src == dst);
        QCOMPARE(s.pixel(256, 256), (ColorBgra{56, 56, 7, 255}));
        QCOMPARE(s.pixel(199, 199), ColorBgra::transparent());
    }

    void historyUndoRedo() {
        auto doc = Document::createBlank({300, 200});
        Layer& layer = doc->layer(0);
        const auto before = layer.surface.snapshot();
        layer.surface.setPixel(10, 10, kRed);
        doc->history().push(TileDiffHistoryItem::create("Paintbrush", "paintbrush", 0, before, layer.surface));
        QCOMPARE(doc->history().count(), 1);
        QVERIFY(doc->isModified());

        doc->undo();
        QCOMPARE(doc->layer(0).surface.pixel(10, 10), ColorBgra::white());
        QVERIFY(!doc->isModified());
        QVERIFY(doc->history().canRedo());

        doc->redo();
        QCOMPARE(doc->layer(0).surface.pixel(10, 10), kRed);

        doc->history().goTo(*doc, 0);
        QCOMPARE(doc->history().position(), 0);
        QCOMPARE(doc->layer(0).surface.pixel(10, 10), ColorBgra::white());
    }

    void historyPushDropsRedo() {
        auto doc = Document::createBlank({64, 64});
        auto edit = [&](ColorBgra c) {
            const auto before = doc->layer(0).surface.snapshot();
            doc->layer(0).surface.setPixel(1, 1, c);
            doc->history().push(TileDiffHistoryItem::create("Edit", "paintbrush", 0, before, doc->layer(0).surface));
        };
        edit(kRed);
        edit(kBlue);
        doc->history().setClean();
        doc->undo();
        QVERIFY(doc->isModified());
        edit(kRed); // discards the saved state in the redo branch
        QCOMPARE(doc->history().count(), 2);
        QVERIFY(!doc->history().canRedo());
        QVERIFY(doc->isModified());
        doc->undo();
        QVERIFY(doc->isModified()); // the saved state is no longer reachable
    }

    void tileDiffWithoutChangeIsNull() {
        TiledSurface s({64, 64});
        QVERIFY(TileDiffHistoryItem::create("x", "x", 0, s.snapshot(), s) == nullptr);
    }

    void blendNormalExact() {
        ColorBgra dst = ColorBgra::fromRgba(0, 0, 0, 255);
        const ColorBgra src = ColorBgra::fromRgba(255, 255, 255, 128);
        blendNormal(&dst, &src, 1, 255);
        QCOMPARE(dst, ColorBgra::fromRgba(128, 128, 128, 255));

        ColorBgra clear = ColorBgra::transparent();
        blendNormal(&clear, &src, 1, 255);
        QCOMPARE(clear, src); // over transparency the source remains

        ColorBgra opaque = ColorBgra::fromRgba(10, 20, 30, 255);
        blendNormal(&opaque, &kRed, 1, 0);
        QCOMPARE(opaque, ColorBgra::fromRgba(10, 20, 30, 255)); // opacity 0 changes nothing
    }

    void compositeLayers() {
        auto doc = Document::createBlank({300, 10}, kBlue);
        Layer top;
        top.name = "Layer 2";
        top.surface = TiledSurface(doc->size());
        top.surface.fill(kRed);
        top.opacity = 128;
        doc->addLayer(std::move(top));

        std::vector<ColorBgra> out(300);
        compositeRect(*doc, {0, 5, 300, 1}, out.data(), 300);
        QCOMPARE(out[0], ColorBgra::fromRgba(128, 0, 127, 255));
        QCOMPARE(out[299], out[0]);

        doc->layer(1).visible = false;
        compositeRect(*doc, {0, 5, 300, 1}, out.data(), 300);
        QCOMPARE(out[0], kBlue);
    }

    void flattenWithUndo() {
        auto doc = Document::createBlank({50, 50}, kBlue);
        Layer top;
        top.name = "Layer 2";
        top.surface = TiledSurface(doc->size());
        top.surface.setPixel(3, 3, kRed);
        doc->addLayer(std::move(top));
        QVERIFY(flattenDocument(*doc));
        QCOMPARE(doc->layerCount(), 1);
        QCOMPARE(doc->layer(0).surface.pixel(3, 3), kRed);
        QCOMPARE(doc->layer(0).surface.pixel(4, 4), kBlue);
        QCOMPARE(QString::fromStdString(doc->history().item(0).name()), QStringLiteral("Flatten"));
        doc->undo();
        QCOMPARE(doc->layerCount(), 2);
        QCOMPARE(doc->layer(1).surface.pixel(3, 3), kRed);
        QVERIFY(!flattenDocument(*Document::createBlank({4, 4})));
    }

    void listenerNotified() {
        auto doc = Document::createBlank({10, 10});
        int pixels = 0;
        int layers = 0;
        const int id = doc->addListener([&](const DocumentChange& c) {
            pixels += c.kind == DocumentChange::Kind::Pixels;
            layers += c.kind == DocumentChange::Kind::Layers;
        });
        doc->notifyPixelsChanged(0, {0, 0, 1, 1});
        Layer extra;
        extra.surface = TiledSurface(doc->size());
        doc->addLayer(std::move(extra));
        QCOMPARE(pixels, 1);
        QCOMPARE(layers, 1);
        doc->removeListener(id);
        doc->notifyPixelsChanged(0, {0, 0, 1, 1});
        QCOMPARE(pixels, 1);
    }

    // --- Selection ------------------------------------------------------------------------------

    void selectionShapes() {
        const Selection rect = Selection::fromRect({2, 3, 4, 5});
        QCOMPARE(rect.bounds(), (Rect{2, 3, 4, 5}));
        QVERIFY(rect.contains(2, 3) && rect.contains(5, 7) && !rect.contains(6, 7) && !rect.contains(2, 8));
        QVERIFY(rect.isRectangle());

        const Selection ellipse = Selection::fromEllipse(0, 0, 10, 10);
        QCOMPARE(ellipse.bounds(), (Rect{0, 0, 10, 10}));
        QVERIFY(ellipse.contains(5, 5) && !ellipse.contains(0, 0) && !ellipse.contains(9, 9));
        QVERIFY(!ellipse.isRectangle());

        // Triangle: pixel centers inside
        const Selection tri = Selection::fromPolygon({{0, 0}, {10, 0}, {0, 10}});
        QVERIFY(tri.contains(0, 0) && tri.contains(8, 0) && !tri.contains(9, 9) && !tri.contains(5, 5));

        std::vector<std::uint8_t> mask(16, 0);
        mask[5] = mask[6] = mask[10] = 1;
        const Selection fromMask = Selection::fromMask(mask, {4, 4});
        QCOMPARE(fromMask.bounds(), (Rect{1, 1, 2, 2}));
        QVERIFY(fromMask.contains(2, 2) && !fromMask.contains(1, 2));
        QVERIFY(Selection::fromRect({0, 0, 0, 5}).isEmpty());
    }

    void selectionCombine() {
        const Selection a = Selection::fromRect({0, 0, 4, 4});
        const Selection b = Selection::fromRect({2, 2, 4, 4});
        QCOMPARE(a.combined(b, SelectionMode::Replace), b);
        QCOMPARE(a.combined(b, SelectionMode::Union).bounds(), (Rect{0, 0, 6, 6}));
        QVERIFY(!a.combined(b, SelectionMode::Union).contains(5, 0));
        QCOMPARE(a.combined(b, SelectionMode::Intersect), Selection::fromRect({2, 2, 2, 2}));
        const Selection excl = a.combined(b, SelectionMode::Exclude);
        QVERIFY(excl.contains(1, 1) && !excl.contains(3, 3) && excl.contains(3, 1));
        const Selection x = a.combined(b, SelectionMode::Xor);
        QVERIFY(x.contains(0, 0) && !x.contains(2, 2) && x.contains(5, 5));
        QVERIFY(Selection{}.combined(a, SelectionMode::Intersect).isEmpty());
        QCOMPARE(Selection{}.combined(a, SelectionMode::Union), a);

        const Selection inv = a.inverted({8, 8});
        QVERIFY(!inv.contains(0, 0) && inv.contains(4, 0) && inv.contains(7, 7));
        QCOMPARE(inv.inverted({8, 8}), a);
        QCOMPARE(a.translated(3, -1).bounds(), (Rect{3, -1, 4, 4}));
        QCOMPARE(a.translated(3, -1).clipped({0, 0, 5, 5}).bounds(), (Rect{3, 0, 2, 3}));
    }

    void selectionOutline() {
        const auto rect = Selection::fromRect({1, 1, 3, 2}).outline();
        QCOMPARE(int(rect.size()), 1);
        QCOMPARE(int(rect[0].size()), 4);
        // Ring: outer and inner outline
        const Selection ring = Selection::fromRect({0, 0, 5, 5}).combined(Selection::fromRect({1, 1, 3, 3}),
                                                                          SelectionMode::Exclude);
        QCOMPARE(int(ring.outline().size()), 2);
        // Two pixels touching only at a corner: two separate outlines
        std::vector<std::uint8_t> mask = {1, 0, 0, 1};
        const auto diagonal = Selection::fromMask(mask, {2, 2}).outline();
        QCOMPARE(int(diagonal.size()), 2);
        QCOMPARE(int(diagonal[0].size()), 4);
        QVERIFY(Selection{}.outline().empty());
    }

    void selectionCommands() {
        auto doc = Document::createBlank({20, 10});
        QVERIFY(!deselect(*doc));
        QVERIFY(!eraseSelection(*doc)); // nothing selected
        QVERIFY(selectAll(*doc));
        QCOMPARE(doc->selection().bounds(), doc->bounds());
        QVERIFY(changeSelection(*doc, Selection::fromRect({2, 2, 5, 5}), "Rectangle Select", "rectSelect"));
        QVERIFY(fillSelection(*doc, kRed));
        QCOMPARE(doc->layer(0).surface.pixel(2, 2), kRed);
        QCOMPARE(doc->layer(0).surface.pixel(7, 2), ColorBgra::white());
        QVERIFY(invertSelection(*doc));
        QVERIFY(eraseSelection(*doc));
        QCOMPARE(int(doc->layer(0).surface.pixel(0, 0).a), 0);
        QCOMPARE(doc->layer(0).surface.pixel(3, 3), kRed);
        QCOMPARE(doc->history().count(), 5);
        doc->undo(); // erase
        doc->undo(); // invert
        QCOMPARE(doc->selection(), Selection::fromRect({2, 2, 5, 5}));
        QCOMPARE(doc->layer(0).surface.pixel(0, 0), ColorBgra::white());
        doc->undo(); // fill
        QCOMPARE(doc->layer(0).surface.pixel(2, 2), ColorBgra::white());
    }

    void cropToSelectionAndUndo() {
        auto doc = Document::createBlank({40, 30});
        doc->layer(0).surface.setPixel(12, 11, kBlue);
        int sizeChanges = 0;
        doc->addListener([&](const DocumentChange& c) { sizeChanges += c.kind == DocumentChange::Kind::Size; });
        QVERIFY(changeSelection(*doc, Selection::fromEllipse(10, 10, 20, 16), "Ellipse Select", "ellipseSelect"));
        QVERIFY(cropToSelection(*doc));
        QCOMPARE(doc->size(), (Size{10, 6}));
        QCOMPARE(sizeChanges, 1);
        QCOMPARE(doc->layer(0).surface.pixel(2, 1), kBlue);
        QCOMPARE(int(doc->layer(0).surface.pixel(0, 0).a), 0); // outside the ellipse
        QCOMPARE(doc->layer(0).surface.pixel(5, 3), ColorBgra::white());
        QCOMPARE(doc->selection().bounds(), (Rect{0, 0, 10, 6}));
        doc->undo();
        QCOMPARE(doc->size(), (Size{40, 30}));
        QCOMPARE(doc->layer(0).surface.pixel(12, 11), kBlue);
        QCOMPARE(doc->selection().bounds(), (Rect{10, 10, 10, 6}));
        doc->redo();
        QCOMPARE(doc->size(), (Size{10, 6}));
    }

    void strokeRespectsSelection() {
        auto doc = Document::createBlank({20, 20});
        doc->setSelection(Selection::fromRect({0, 0, 10, 20}));
        StrokeRasterizer stroke(*doc, 0, kRed, PaintBlend::Normal);
        stroke.addPixelLine(0, 5, 19, 5);
        QCOMPARE(doc->layer(0).surface.pixel(9, 5), kRed);
        QCOMPARE(doc->layer(0).surface.pixel(10, 5), ColorBgra::white());
    }

    // --- Phase 3: blend modes, resampling, image and layers -------------------------------------

    void blendModeChannels() {
        // Known values of the standard formulas (b = bottom, s = top)
        QCOMPARE(blendChannel(BlendMode::Multiply, 255, 128), 128);
        QCOMPARE(blendChannel(BlendMode::Multiply, 128, 128), 64);
        QCOMPARE(blendChannel(BlendMode::Additive, 200, 100), 255);
        QCOMPARE(blendChannel(BlendMode::Screen, 0, 128), 128);
        QCOMPARE(blendChannel(BlendMode::Screen, 128, 128), 192);
        QCOMPARE(blendChannel(BlendMode::Difference, 30, 200), 170);
        QCOMPARE(blendChannel(BlendMode::Negation, 200, 200), 110); // 255 − |255 − 400|
        QCOMPARE(blendChannel(BlendMode::Lighten, 30, 200), 200);
        QCOMPARE(blendChannel(BlendMode::Darken, 30, 200), 30);
        QCOMPARE(blendChannel(BlendMode::Xor, 0b1100, 0b1010), 0b0110);
        QCOMPARE(blendChannel(BlendMode::Overlay, 64, 128), 64);
        QCOMPARE(blendChannel(BlendMode::Overlay, 255, 0), 255);
        QCOMPARE(blendChannel(BlendMode::ColorDodge, 128, 255), 255);
        QCOMPARE(blendChannel(BlendMode::ColorBurn, 128, 0), 0);
        QCOMPARE(blendChannel(BlendMode::Reflect, 128, 128), 129); // 128² / 127
        QCOMPARE(blendChannel(BlendMode::Glow, 128, 128), 129);
        for (int m = 0; m < kBlendModeCount; ++m) {
            QVERIFY(QByteArray(blendModeName(BlendMode(m))).size() > 0);
        }
    }

    void blendLayerAlpha() {
        // Opaque over opaque: pure blend function
        ColorBgra d = ColorBgra::fromRgba(200, 100, 50);
        const ColorBgra s = ColorBgra::fromRgba(100, 100, 100);
        blendLayer(BlendMode::Multiply, &d, &s, 1, 255);
        QCOMPARE(d, ColorBgra::fromRgba(78, 39, 20));
        // Over transparent: the top color unchanged
        ColorBgra t = ColorBgra::transparent();
        blendLayer(BlendMode::Difference, &t, &s, 1, 255);
        QCOMPARE(t, s);
        // Half opacity: between bottom and blend result
        ColorBgra h = ColorBgra::fromRgba(200, 200, 200);
        const ColorBgra k = ColorBgra::black();
        blendLayer(BlendMode::Screen, &h, &k, 1, 128); // Screen with black changes nothing
        QCOMPARE(h, ColorBgra::fromRgba(200, 200, 200));
        // In the document the top layer's mode applies
        auto doc = Document::createBlank({4, 4}, ColorBgra::fromRgba(200, 100, 50));
        Layer top;
        top.name = "top";
        top.blendMode = BlendMode::Multiply;
        top.surface = TiledSurface({4, 4});
        top.surface.fill(ColorBgra::fromRgba(100, 100, 100));
        doc->addLayer(std::move(top));
        QCOMPARE(flatten(*doc)[0], ColorBgra::fromRgba(78, 39, 20));
    }

    void resampleModes() {
        ImageBuffer src({4, 4}, ColorBgra::white());
        src.at(0, 0) = ColorBgra::black();
        for (int m = 0; m < kResamplingModeCount; ++m) {
            const auto mode = ResamplingMode(m);
            const ImageBuffer up = resample(src, {8, 8}, mode, true);
            QCOMPARE(up.size, (Size{8, 8}));
            const ImageBuffer down = resample(src, {2, 2}, mode, false);
            QCOMPARE(down.size, (Size{2, 2}));
            QVERIFY2(QByteArray(resamplingModeName(mode)).size() > 0, resamplingModeName(mode));
        }
        // Nearest neighbor doubles exactly
        const ImageBuffer nn = resample(src, {8, 8}, ResamplingMode::NearestNeighbor, false);
        QCOMPARE(nn.at(1, 1), ColorBgra::black());
        QCOMPARE(nn.at(2, 1), ColorBgra::white());
        // Fant when halving = mean of a 2×2 block (without gamma correction)
        const ImageBuffer fant = resample(src, {2, 2}, ResamplingMode::Fant, false);
        QCOMPARE(fant.at(0, 0), ColorBgra::fromRgba(191, 191, 191));
        QCOMPARE(fant.at(1, 1), ColorBgra::white());
        // With gamma correction the mean gets brighter (averaged linearly)
        const ImageBuffer gamma = resample(src, {2, 2}, ResamplingMode::Fant, true);
        QVERIFY(gamma.at(0, 0).r > 191);
        // A uniform area stays the same (also at the edges)
        const ImageBuffer flat({5, 3}, ColorBgra::fromRgba(10, 20, 30, 200));
        for (int m = 0; m < kResamplingModeCount; ++m) {
            const ImageBuffer r = resample(flat, {13, 7}, ResamplingMode(m), true);
            QCOMPARE(r.at(0, 0), ColorBgra::fromRgba(10, 20, 30, 200));
            QCOMPARE(r.at(12, 6), ColorBgra::fromRgba(10, 20, 30, 200));
        }
    }

    void flipAndRotateImage() {
        auto doc = Document::createBlank({3, 2});
        doc->layer(0).surface.setPixel(0, 0, kRed);
        doc->setSelection(Selection::fromRect({0, 0, 1, 1}));
        QVERIFY(flipImage(*doc, FlipDirection::Horizontal));
        QCOMPARE(doc->layer(0).surface.pixel(2, 0), kRed);
        QCOMPARE(doc->selection().bounds(), (Rect{2, 0, 1, 1}));
        doc->undo();
        QCOMPARE(doc->layer(0).surface.pixel(0, 0), kRed);

        QVERIFY(rotateImage(*doc, 1)); // clockwise: top left → top right
        QCOMPARE(doc->size(), (Size{2, 3}));
        QCOMPARE(doc->layer(0).surface.pixel(1, 0), kRed);
        QCOMPARE(doc->selection().bounds(), (Rect{1, 0, 1, 1}));
        QCOMPARE(QString::fromStdString(doc->history().item(doc->history().position() - 1).name()),
                 QStringLiteral("Rotate 90° Clockwise")); // spelling as in the original
        doc->undo();
        QVERIFY(rotateImage(*doc, 3)); // counterclockwise: top left → bottom left
        QCOMPARE(doc->layer(0).surface.pixel(0, 2), kRed);
        doc->undo();
        QVERIFY(rotateImage(*doc, 2));
        QCOMPARE(doc->size(), (Size{3, 2}));
        QCOMPARE(doc->layer(0).surface.pixel(2, 1), kRed);
        doc->undo();
        QCOMPARE(doc->size(), (Size{3, 2}));
        QCOMPARE(doc->layer(0).surface.pixel(0, 0), kRed);
    }

    void resizeAndCanvas() {
        auto doc = Document::createBlank({10, 10});
        doc->setSelection(Selection::fromRect({0, 0, 5, 5}));
        QVERIFY(resizeImage(*doc, {20, 30}, ResamplingMode::Bicubic, true, 96, 96));
        QCOMPARE(doc->size(), (Size{20, 30}));
        QCOMPARE(doc->selection().bounds(), (Rect{0, 0, 10, 15}));
        QCOMPARE(doc->layer(0).surface.pixel(19, 29), ColorBgra::white());
        QVERIFY(!resizeImage(*doc, {20, 30}, ResamplingMode::Bicubic, true, 96, 96)); // no change
        doc->undo();
        QCOMPARE(doc->size(), (Size{10, 10}));

        // Canvas, center anchor, new area in the base color
        QCOMPARE(anchorOffset({10, 10}, {14, 13}, Anchor::Center), (Point{2, 1}));
        QCOMPARE(anchorOffset({10, 10}, {14, 13}, Anchor::BottomRight), (Point{4, 3}));
        Layer top;
        top.name = "top";
        top.surface = TiledSurface({10, 10});
        doc->addLayer(std::move(top));
        QVERIFY(resizeCanvas(*doc, {14, 14}, Anchor::Center, kBlue));
        QCOMPARE(doc->layer(0).surface.pixel(0, 0), kBlue);
        QCOMPARE(doc->layer(0).surface.pixel(2, 2), ColorBgra::white());
        QCOMPARE(doc->layer(1).surface.pixel(0, 0), ColorBgra::transparent());
        QCOMPARE(doc->selection().bounds(), (Rect{2, 2, 5, 5}));
        // Shrinking crops
        QVERIFY(resizeCanvas(*doc, {4, 4}, Anchor::TopLeft, std::nullopt));
        QCOMPARE(doc->size(), (Size{4, 4}));
        QCOMPARE(doc->layer(0).surface.pixel(3, 3), ColorBgra::white());
        doc->undo();
        doc->undo();
        QCOMPARE(doc->size(), (Size{10, 10}));
    }

    void layerOrderRotateAndProfile() {
        // Parity audit: Layers menu and Image ▸ Color Profile as in the original 5.2
        auto doc = Document::createBlank({8, 8});
        addNewLayer(*doc);
        addNewLayer(*doc);
        addNewLayer(*doc); // Background, Layer 2, Layer 3, Layer 4 (active)
        const auto last = [&] { return doc->history().item(doc->history().position() - 1).name(); };
        QVERIFY(!moveLayerTo(*doc, 3));
        QVERIFY(moveLayerTo(*doc, 0));
        QCOMPARE(last(), std::string("Move Layer to Bottom"));
        QCOMPARE(doc->layer(0).name, std::string("Layer 4"));
        QCOMPARE(doc->layer(1).name, std::string("Background"));
        QCOMPARE(doc->activeLayerIndex(), 0);
        QVERIFY(moveLayer(*doc, 1));
        QCOMPARE(last(), std::string("Move Layer Up"));
        QVERIFY(moveLayerTo(*doc, 3));
        QCOMPARE(last(), std::string("Move Layer to Top"));
        QCOMPARE(doc->layer(3).name, std::string("Layer 4"));
        QCOMPARE(doc->layer(0).name, std::string("Background"));
        doc->undo();
        QCOMPARE(doc->layer(1).name, std::string("Layer 4"));

        doc->setActiveLayerIndex(0);
        doc->layer(0).surface.setPixel(0, 0, kBlue);
        QVERIFY(rotateLayer180(*doc));
        QCOMPARE(last(), std::string("Rotate 180°"));
        QCOMPARE(doc->layer(0).surface.pixel(7, 7), kBlue);
        QVERIFY(flipLayer(*doc, FlipDirection::Horizontal));
        QCOMPARE(last(), std::string("Flip Horizontal"));

        // Assign color profile: only the profile; convert: profile and layers, both undoable
        const std::vector<std::uint8_t> p3{1, 2, 3};
        assignColorProfile(*doc, p3);
        QCOMPARE(last(), std::string("Assign Color Profile"));
        QCOMPARE(doc->metadata().iccProfile, p3);
        doc->undo();
        QVERIFY(doc->metadata().iccProfile.empty());
        doc->redo();
        std::vector<Layer> converted = doc->layers();
        converted[0].surface.setPixel(1, 1, kRed);
        convertColorProfile(*doc, {}, std::move(converted));
        QCOMPARE(last(), std::string("Convert Color Profile"));
        QVERIFY(doc->metadata().iccProfile.empty());
        QCOMPARE(doc->layer(0).surface.pixel(1, 1), kRed);
        doc->undo();
        QCOMPARE(doc->metadata().iccProfile, p3);
        QVERIFY(doc->layer(0).surface.pixel(1, 1) != kRed);
    }

    void layerOperations() {
        auto doc = Document::createBlank({8, 8});
        QVERIFY(!deleteLayer(*doc)); // the last layer stays
        QVERIFY(!mergeLayerDown(*doc));
        QVERIFY(addNewLayer(*doc));
        QCOMPARE(doc->layerCount(), 2);
        QCOMPARE(doc->activeLayerIndex(), 1);
        QCOMPARE(doc->layer(1).name, std::string("Layer 2"));
        QVERIFY(addNewLayer(*doc));
        QCOMPARE(doc->layer(2).name, std::string("Layer 3"));
        doc->layer(2).surface.fill(kRed);
        QVERIFY(duplicateLayer(*doc));
        QCOMPARE(doc->layerCount(), 4);
        QCOMPARE(doc->layer(3).name, std::string("Layer 3 copy"));
        QCOMPARE(doc->layer(3).surface.pixel(0, 0), kRed);

        // Moving
        QVERIFY(!moveLayer(*doc, 1)); // already at the top
        QVERIFY(moveLayer(*doc, -1));
        QCOMPARE(doc->activeLayerIndex(), 2);
        QCOMPARE(doc->layer(3).name, std::string("Layer 3"));

        // Properties with history
        LayerProperties p = layerProperties(doc->layer(2));
        p.opacity = 128;
        p.blendMode = BlendMode::Screen;
        p.name = "Glow";
        QVERIFY(setLayerProperties(*doc, 2, p));
        QVERIFY(!setLayerProperties(*doc, 2, p)); // unchanged
        QCOMPARE(doc->layer(2).name, std::string("Glow"));
        doc->undo();
        QCOMPARE(doc->layer(2).opacity, std::uint8_t(255));
        doc->redo();

        // Merging takes mode and opacity into account
        doc->setActiveLayerIndex(1);
        QVERIFY(deleteLayer(*doc)); // "Layer 2" gone
        QCOMPARE(doc->activeLayerIndex(), 0);
        doc->setActiveLayerIndex(1);
        QVERIFY(mergeLayerDown(*doc)); // "Glow" (red, Screen, 50 %) into the white background
        QCOMPARE(doc->layerCount(), 2);
        QCOMPARE(doc->layer(0).surface.pixel(0, 0), ColorBgra::white()); // Screen over white stays white

        // Flipping the active layer
        doc->layer(0).surface.setPixel(0, 0, kBlue);
        doc->setActiveLayerIndex(0);
        QVERIFY(flipLayer(*doc, FlipDirection::Vertical));
        QCOMPARE(doc->layer(0).surface.pixel(0, 7), kBlue);
        QCOMPARE(doc->layer(1).surface.pixel(0, 0), kRed); // other layers untouched

        // Image as new layer, canvas grows if needed
        ImageBuffer img({12, 4}, kRed);
        QVERIFY(addImageAsLayer(*doc, img, "Import", {0, 0}, true, "Import from File", "import"));
        QCOMPARE(doc->size(), (Size{12, 8}));
        QCOMPARE(doc->layerCount(), 3);
        QCOMPARE(doc->layer(1).name, std::string("Import"));
        doc->undo();
        QCOMPARE(doc->size(), (Size{8, 8}));
        QCOMPARE(doc->layerCount(), 2);
    }

    void clipboardHelpers() {
        auto doc = zen::core::Document::createBlank({40, 30}, ColorBgra::fromRgba(0, 0, 255));
        doc->setSelection(Selection::fromEllipse(10, 5, 30, 25));
        const auto copied = zen::core::copyPixels(*doc, false);
        QVERIFY(copied);
        QCOMPARE(copied->image.size, (zen::core::Size{20, 20}));
        QCOMPARE(copied->origin, (zen::core::Point{10, 5}));
        QCOMPARE(int(copied->image.at(0, 0).a), 0);    // corner outside the ellipse
        QCOMPARE(copied->image.at(10, 10), ColorBgra::fromRgba(0, 0, 255));

        const auto bytes = zen::core::serializeSelection(doc->selection());
        const auto back = zen::core::deserializeSelection(bytes);
        QVERIFY(back);
        QCOMPARE(*back, doc->selection());
        auto broken = bytes;
        broken.resize(broken.size() - 3);
        QVERIFY(!zen::core::deserializeSelection(broken));
        QVERIFY(!zen::core::deserializeSelection({1, 2, 3}));
        QVERIFY(zen::core::deserializeSelection(zen::core::serializeSelection(Selection{}))->isEmpty());

        QVERIFY(zen::core::cutPixels(*doc));
        QCOMPARE(int(doc->layer(0).surface.pixel(20, 15).a), 0);
        QCOMPARE(QString::fromStdString(doc->history().item(0).name()), QStringLiteral("Cut"));

        QCOMPARE(zen::core::pastePosition({100, 100}, {30, 30}, {90, 10}), (zen::core::Point{70, 10}));
        QCOMPARE(zen::core::pastePosition({100, 100}, {300, 30}, {50, 50}), (zen::core::Point{0, 50}));
        const auto fresh = zen::core::documentFromImage(copied->image);
        QCOMPARE(fresh->size(), (zen::core::Size{20, 20}));
        QCOMPARE(fresh->layer(0).surface.pixel(10, 10), ColorBgra::fromRgba(0, 0, 255));
    }

    void recolorMath() {
        using zen::core::ColorBgra;
        const ColorBgra red = ColorBgra::fromRgba(200, 20, 20);
        const ColorBgra blue = ColorBgra::fromRgba(0, 0, 255);
        // The sample itself becomes the replacement color
        QCOMPARE(zen::core::recolorPixel(red, red, blue, 0.5, true, 255), blue);
        // Shading is kept: slightly darker red → slightly darker blue
        const ColorBgra darker = ColorBgra::fromRgba(180, 10, 10);
        const ColorBgra out = zen::core::recolorPixel(darker, red, blue, 0.5, true, 255);
        QCOMPARE(int(out.b), 245);
        QCOMPARE(int(out.r), 0);
        // not similar: unchanged; half coverage: half
        QCOMPARE(zen::core::recolorPixel(ColorBgra::white(), red, blue, 0.2, true, 255), ColorBgra::white());
        const ColorBgra half = zen::core::recolorPixel(red, red, blue, 0.5, true, 128);
        QVERIFY(half.r > 90 && half.r < 110);
        QVERIFY(half.b > 130 && half.b < 145); // 20 → 255 halfway
    }

    void strokeGeometry() {
        using namespace zen::core;
        const std::vector<PointF> pts{{0, 0}, {10, 30}, {20, 30}, {30, 0}};
        // Straight: points unchanged; spline passes through all points; Bézier only through the ends
        QCOMPARE(int(flattenCurve(CurveType::Straight, pts).size()), 4);
        const auto spline = flattenCurve(CurveType::Spline, pts);
        auto passes = [](const std::vector<PointF>& line, PointF p) {
            for (const PointF& q : line) {
                if (std::hypot(q.x - p.x, q.y - p.y) < 1e-6) {
                    return true;
                }
            }
            return false;
        };
        QVERIFY(passes(spline, {10, 30}) && passes(spline, {20, 30}));
        const auto bezier = flattenCurve(CurveType::Bezier, pts);
        QVERIFY(!passes(bezier, {10, 30}));
        QVERIFY(passes(bezier, {30, 0}));
        QCOMPARE(int(dashPattern(DashStyle::Solid).size()), 0);
        QCOMPARE(int(dashPattern(DashStyle::DashDotDot).size()), 6);

        // Horizontal line, width 4, flat caps: covers y 8..11, ends at x = 40
        auto doc = Document::createBlank({60, 20});
        doc->layer(0).surface.fill(ColorBgra::transparent());
        {
            StrokeRasterizer r(*doc, 0, ColorBgra::black(), PaintBlend::Normal);
            StrokeStyle st;
            st.width = 4;
            st.antialias = false;
            strokePolyline(r, {{10, 10}, {40, 10}}, st);
        }
        auto& surf = doc->layer(0).surface;
        QCOMPARE(int(surf.pixel(20, 8).a), 255);
        QCOMPARE(int(surf.pixel(20, 11).a), 255);
        QCOMPARE(int(surf.pixel(20, 12).a), 0);
        QCOMPARE(int(surf.pixel(41, 10).a), 0);
        // Dashed: gap after 3 × width
        doc->layer(0).surface.fill(ColorBgra::transparent());
        {
            StrokeRasterizer r(*doc, 0, ColorBgra::black(), PaintBlend::Normal);
            StrokeStyle st;
            st.width = 2;
            st.antialias = false;
            st.dash = DashStyle::Dash;
            strokePolyline(r, {{0, 10}, {40, 10}}, st);
        }
        QCOMPARE(int(surf.pixel(2, 10).a), 255);
        QCOMPARE(int(surf.pixel(6, 10).a), 0);
        QCOMPARE(int(surf.pixel(9, 10).a), 255);
        // Filled arrow at the end: wider than the line
        doc->layer(0).surface.fill(ColorBgra::transparent());
        {
            StrokeRasterizer r(*doc, 0, ColorBgra::black(), PaintBlend::Normal);
            StrokeStyle st;
            st.width = 2;
            st.endCap = LineCap::FilledArrow;
            strokePolyline(r, {{5, 10}, {50, 10}}, st);
        }
        QVERIFY(surf.pixel(45, 8).a > 128); // covered only by the tip (line: y 9–10)
        QCOMPARE(int(surf.pixel(30, 8).a), 0);
    }

    void gradientMath() {
        using namespace zen::core;
        GradientParams p;
        p.start = {100, 0};
        p.end = {300, 0};
        // Linear: at pixel coordinates, truncated as in the original (100 → 0, 150 → 63, 200 → 127, 299 → 253)
        QCOMPARE(int(gradientColor(p.startColor, p.endColor, gradientPosition(p, 150, 7)).r), 63);
        QCOMPARE(int(gradientColor(p.startColor, p.endColor, gradientPosition(p, 200, 7)).r), 127);
        QCOMPARE(int(gradientColor(p.startColor, p.endColor, gradientPosition(p, 299, 7)).r), 253);
        QCOMPARE(gradientPosition(p, 50, 0), -0.25);
        p.type = GradientType::LinearReflected;
        QCOMPARE(gradientPosition(p, 50, 0), 0.25);
        p.type = GradientType::Radial;
        QCOMPARE(gradientPosition(p, 100, 200), 1.0);
        p.type = GradientType::Diamond;
        QCOMPARE(gradientPosition(p, 150, 50), 0.5);
        p.type = GradientType::Conical;
        QCOMPARE(gradientPosition(p, 0, 0), 1.0);
        QCOMPARE(gradientPosition(p, 200, 0), 0.0);
        QCOMPARE(applyGradientRepeat(GradientRepeat::None, 1.5), 1.0);
        QCOMPARE(applyGradientRepeat(GradientRepeat::Sawtooth, 1.25), 0.25);
        QCOMPARE(applyGradientRepeat(GradientRepeat::Triangle, 1.25), 0.75);
        QCOMPARE(applyGradientRepeat(GradientRepeat::Triangle, -0.25), 0.25);

        // Transparency mode: opaque at the start, transparent at the end; only inside the selection
        auto doc = Document::createBlank({40, 10});
        doc->setSelection(Selection::fromRect({0, 0, 30, 10}));
        GradientParams alpha;
        alpha.alphaOnly = true;
        alpha.start = {0, 0};
        alpha.end = {20, 0};
        const auto before = doc->layer(0).surface.snapshot();
        renderGradient(*doc, 0, before, alpha);
        QCOMPARE(int(doc->layer(0).surface.pixel(0, 5).a), 255);
        QCOMPARE(int(doc->layer(0).surface.pixel(25, 5).a), 0);
        QCOMPARE(int(doc->layer(0).surface.pixel(35, 5).a), 255); // outside the selection
        QVERIFY(std::abs(int(doc->layer(0).surface.pixel(10, 5).a) - 128) <= 1);
        // Redrawing always starts from the previous state
        alpha.end = {40, 0};
        renderGradient(*doc, 0, before, alpha);
        QVERIFY(doc->layer(0).surface.pixel(25, 5).a > 50);
        // Blend mode: Multiply black → white over white yields the gradient itself
        auto doc2 = Document::createBlank({40, 10});
        GradientParams mul;
        mul.blendMode = BlendMode::Multiply;
        mul.start = {0, 0};
        mul.end = {40, 0};
        renderGradient(*doc2, 0, doc2->layer(0).surface.snapshot(), mul);
        QCOMPARE(int(doc2->layer(0).surface.pixel(0, 0).r), 0);
        QVERIFY(doc2->layer(0).surface.pixel(39, 0).r > 240);
    }

    void rotateZoomMapping() {
        using zen::core::ImageBuffer;
        using zen::core::RotateZoom;
        ImageBuffer src({40, 20});
        for (int y = 0; y < 20; ++y) {
            for (int x = 0; x < 40; ++x) {
                src.at(x, y) = ColorBgra::fromRgba(std::uint8_t(x * 6), std::uint8_t(y * 12), 0);
            }
        }
        RotateZoom p;
        p.nearest = true;
        p.quality = 1;
        QVERIFY(zen::core::rotateZoom(src, p).pixels == src.pixels);
        p.angle = 180;
        const ImageBuffer turned = zen::core::rotateZoom(src, p);
        QCOMPARE(turned.at(0, 0), src.at(39, 19));
        QCOMPARE(turned.at(39, 5), src.at(0, 14));
        // Zoom 2: the center stays, edges are enlarged
        p.angle = 0;
        p.zoom = 2;
        const ImageBuffer zoomed = zen::core::rotateZoom(src, p);
        QCOMPARE(zoomed.at(0, 0), src.at(10, 5));
        // Zooming out without tiling leaves the border empty, with repeat it does not
        p.zoom = 0.5;
        QCOMPARE(int(zen::core::rotateZoom(src, p).at(0, 0).a), 0);
        p.tiling = RotateZoom::Tiling::Repeat;
        QCOMPARE(int(zen::core::rotateZoom(src, p).at(0, 0).a), 255);
        p.tiling = RotateZoom::Tiling::Mirror;
        QCOMPARE(int(zen::core::rotateZoom(src, p).at(0, 0).a), 255);
        // Pan: 10 = half the width
        p = {};
        p.nearest = true;
        p.quality = 1;
        p.panX = 10;
        const ImageBuffer panned = zen::core::rotateZoom(src, p);
        QCOMPARE(panned.at(25, 3), src.at(5, 3));
        QCOMPARE(int(panned.at(5, 3).a), 0);
        // Tilt foreshortens in perspective: the center stays, corners become empty
        p = {};
        p.tilt = 60;
        const ImageBuffer tilted = zen::core::rotateZoom(src, p);
        QVERIFY(tilted.at(20, 10).a > 200);
        QVERIFY(!(tilted.pixels == src.pixels));

        auto doc = zen::core::Document::createBlank({40, 20});
        p = {};
        QVERIFY(!zen::core::rotateZoomLayer(*doc, p)); // no change
        p.angle = 45;
        QVERIFY(zen::core::rotateZoomLayer(*doc, p));
        QCOMPARE(QString::fromStdString(doc->history().item(0).name()), QStringLiteral("Rotate / Zoom"));
        QVERIFY(doc->layer(0).surface.pixel(0, 0).a < 64); // corner rotated away
    }

    void transformSampling() {
        ImageBuffer src({2, 1});
        src.at(0, 0) = kRed;
        src.at(1, 0) = kBlue;
        QCOMPARE(sample(src, 0.5, 0.5, Interpolation::Bilinear), kRed);
        QCOMPARE(sample(src, 1.0, 0.5, Interpolation::Bilinear), ColorBgra::fromRgba(128, 0, 128));
        QCOMPARE(sample(src, 1.5, 0.5, Interpolation::Bicubic), kBlue);
        QCOMPARE(sample(src, -3, 0.5, Interpolation::Bicubic), ColorBgra::transparent());
        const Affine r = Affine::around({5, 5}, Affine::rotation(std::numbers::pi / 2));
        const PointF p = r.map({6, 5});
        QVERIFY(std::abs(p.x - 5) < 1e-9 && std::abs(p.y - 6) < 1e-9);
        const Affine inv = r.inverted();
        const PointF q = inv.map(p);
        QVERIFY(std::abs(q.x - 6) < 1e-9 && std::abs(q.y - 5) < 1e-9);
        QCOMPARE(mappedBounds({0, 0, 10, 4}, Affine::rotation(std::numbers::pi / 2)), (Rect{-4, 0, 4, 10}));
    }
};

QTEST_APPLESS_MAIN(TestCore)
#include "tst_core.moc"
