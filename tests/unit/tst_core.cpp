// SPDX-License-Identifier: GPL-3.0-or-later
// Tests for the image core: tiles, history, compositor, layer stack.
#include <zen/core/Compositor.h>
#include <zen/core/Document.h>
#include <zen/core/LayerOperations.h>
#include <zen/core/TileDiffHistoryItem.h>

#include <QTest>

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
char* toString(const Rect& r) {
    return qstrdup(QByteArray("Rect(") + QByteArray::number(r.x) + ',' + QByteArray::number(r.y) + ' ' +
                   QByteArray::number(r.width) + 'x' + QByteArray::number(r.height) + ')');
}
} // namespace zen::core

class TestCore : public QObject {
    Q_OBJECT

private slots:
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
};

QTEST_APPLESS_MAIN(TestCore)
#include "tst_core.moc"
