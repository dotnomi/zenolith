// SPDX-License-Identifier: GPL-3.0-or-later
// Tests for the property system, effect runner, catalog, adjustments and blurs.
#include <zen/core/Document.h>
#include <zen/core/Selection.h>
#include <zen/effects/Effect.h>
#include <zen/effects/PixelMath.h>

#include <QElapsedTimer>
#include <QFile>
#include <QTest>

#include <cstring>

#include <map>
#include <set>

using namespace zen;
using namespace zen::effects;
using core::ColorBgra;

namespace {

core::ImageBuffer gradientImage(int w = 32, int h = 24) {
    core::ImageBuffer img({w, h});
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            img.at(x, y) = ColorBgra::fromRgba(std::uint8_t(x * 255 / (w - 1)), std::uint8_t(y * 255 / (h - 1)),
                                               std::uint8_t((x + y) * 4 % 256), 255);
        }
    }
    return img;
}

const Effect& fx(const char* id) {
    const Effect* e = EffectRegistry::builtin().byId(id);
    if (!e) {
        qFatal("Effect missing: %s", id);
    }
    return *e;
}

core::ImageBuffer run(const char* id, const core::ImageBuffer& src, const std::map<std::string, double>& set = {},
                      const core::Selection& selection = {}) {
    const Effect& e = fx(id);
    PropertyValues v = PropertyValues::defaults(e.schema());
    for (const auto& [k, val] : set) {
        v.setNumber(k, val);
    }
    core::ImageBuffer dst;
    runEffect(e, src, dst, v, {}, selection);
    return dst;
}

int maxDiff(const core::ImageBuffer& a, const core::ImageBuffer& b) {
    int m = 0;
    for (std::size_t i = 0; i < a.pixels.size(); ++i) {
        const ColorBgra p = a.pixels[i], q = b.pixels[i];
        m = std::max({m, std::abs(p.b - q.b), std::abs(p.g - q.g), std::abs(p.r - q.r), std::abs(p.a - q.a)});
    }
    return m;
}

} // namespace

class TestEffects : public QObject {
    Q_OBJECT

private slots:
    void propertyDefaults() {
        const PropertySchema schema = {Property::integer("a", "A", 0, 10, 3), Property::real("b", "B", 0, 1, 0.5),
                                       Property::flag("c", "C", true), Property::pan("d", "D", {0.25, -0.5}),
                                       Property::color("e", "E", ColorBgra::white()),
                                       Property::choice("f", "F", {"x", "y"}, 1), Property::note("Note")};
        const PropertyValues v = PropertyValues::defaults(schema);
        QCOMPARE(v.integer("a"), 3);
        QCOMPARE(v.number("b"), 0.5);
        QVERIFY(v.flag("c"));
        QCOMPARE(v.point("d").x, 0.25);
        QCOMPARE(v.point("d").y, -0.5);
        QVERIFY(v.color("e") == ColorBgra::white());
        QCOMPARE(v.choice("f"), 1);
    }

    void catalogMatchesOriginal() {
        const auto& cat = effectCatalog();
        int adjustments = 0;
        std::map<std::string, int> perCategory;
        std::set<std::string> ids;
        for (const CatalogEntry& e : cat) {
            QVERIFY2(ids.insert(e.inventoryId).second, e.inventoryId.c_str());
            if (e.category == "Adjustments") {
                ++adjustments;
            } else {
                ++perCategory[e.category];
            }
        }
        QCOMPARE(adjustments, 13);
        const std::vector<int> sizes = {2, 6, 7, 1, 2, 4, 5, 10, 11};
        QCOMPARE(effectCategories().size(), sizes.size());
        for (std::size_t i = 0; i < sizes.size(); ++i) {
            QCOMPARE(perCategory[effectCategories()[i]], sizes[i]);
        }
        // Every built-in effect is listed in the catalog with the same details
        for (const auto& e : EffectRegistry::builtin().all()) {
            const EffectInfo info = e->info();
            const auto it = std::find_if(cat.begin(), cat.end(),
                                         [&](const CatalogEntry& c) { return c.inventoryId == info.inventoryId; });
            QVERIFY2(it != cat.end(), info.id.c_str());
            QCOMPARE(QString::fromStdString(it->name), QString::fromStdString(info.name));
            QCOMPARE(QString::fromStdString(it->category), QString::fromStdString(info.category));
            QCOMPARE(it->hasDialog, info.hasDialog);
            QCOMPARE(QString::fromStdString(it->shortcut), QString::fromStdString(info.shortcut));
            QCOMPARE(info.hasDialog, !e->schema().empty() || info.id == "levels");
        }
    }

    void everyCatalogEntryIsImplemented() {
        QCOMPARE(EffectRegistry::builtin().all().size(), effectCatalog().size());
        // All effects run with default values and change the image (except a few neutral ones)
        const core::ImageBuffer img = gradientImage(48, 40);
        const std::set<std::string> neutral = {"brightness-contrast", "hue-saturation", "temperature-tint", "exposure",
                                               "shadows-highlights", "levels", "curves", "straighten",
                                               "red-eye", "quantize", "morphology", "auto-level", "drop-shadow"};
        for (const auto& e : EffectRegistry::builtin().all()) {
            core::ImageBuffer dst;
            PropertyValues v = PropertyValues::defaults(e->schema());
            QVERIFY(runEffect(*e, img, dst, v, {}, {}));
            QCOMPARE(dst.size, img.size);
            if (!neutral.contains(e->info().id)) {
                QVERIFY2(maxDiff(dst, img) > 0, e->info().id.c_str());
            }
            // Shaped selection: everything outside stays unchanged
            core::ImageBuffer sel;
            QVERIFY(runEffect(*e, img, sel, v, {}, core::Selection::fromEllipse(8, 8, 30, 30)));
            QVERIFY2(sel.at(0, 0) == img.at(0, 0) && sel.at(47, 39) == img.at(47, 39), e->info().id.c_str());
        }
    }

    /// With ZEN_EFFECT_GALLERY=<folder> (containing in.raw as BGRA, dimensions in size.txt) all
    /// effects are computed with default values and stored as <id>.raw – for visual inspection.
    void gallery() {
        const QByteArray dir = qgetenv("ZEN_EFFECT_GALLERY");
        if (dir.isEmpty()) {
            QSKIP("ZEN_EFFECT_GALLERY not set");
        }
        QFile sizeFile(QString::fromUtf8(dir + "/size.txt"));
        QVERIFY(sizeFile.open(QIODevice::ReadOnly));
        const QList<QByteArray> parts = sizeFile.readAll().trimmed().split(' ');
        core::ImageBuffer img({parts[0].toInt(), parts[1].toInt()});
        QFile in(QString::fromUtf8(dir + "/in.raw"));
        QVERIFY(in.open(QIODevice::ReadOnly));
        const QByteArray data = in.readAll();
        QCOMPARE(qsizetype(img.pixels.size() * 4), data.size());
        std::memcpy(img.pixels.data(), data.constData(), std::size_t(data.size()));
        for (const auto& e : EffectRegistry::builtin().all()) {
            core::ImageBuffer dst;
            EffectEnvironment env;
            QElapsedTimer timer;
            timer.start();
            runEffect(*e, img, dst, PropertyValues::defaults(e->schema()), env, {});
            qInfo("%-22s %6lld ms", e->info().id.c_str(), timer.elapsed());
            QFile out(QString::fromUtf8(dir + "/") + QString::fromStdString(e->info().id) + QStringLiteral(".raw"));
            QVERIFY(out.open(QIODevice::WriteOnly));
            out.write(reinterpret_cast<const char*>(dst.pixels.data()), qint64(dst.pixels.size() * 4));
        }
    }

    void invertAndBlackWhite() {
        const core::ImageBuffer img = gradientImage();
        QCOMPARE(maxDiff(run("invert-colors", run("invert-colors", img)), img), 0);
        const core::ImageBuffer inv = run("invert-colors", img);
        QCOMPARE(int(inv.at(0, 0).r), 255 - img.at(0, 0).r);
        QCOMPARE(int(inv.at(0, 0).a), 255);
        QCOMPARE(int(run("invert-alpha", img).at(3, 3).a), 0);
        const core::ImageBuffer bw = run("black-and-white", img);
        for (const ColorBgra c : bw.pixels) {
            QVERIFY(c.r == c.g && c.g == c.b);
        }
    }

    void neutralDefaultsKeepImage() {
        const core::ImageBuffer img = gradientImage();
        for (const char* id : {"brightness-contrast", "hue-saturation", "temperature-tint", "exposure",
                               "shadows-highlights", "levels"}) {
            QVERIFY2(maxDiff(run(id, img), img) <= 1, id);
        }
        QVERIFY(maxDiff(run("sepia", img), img) > 10);
    }

    void posterizeAndContrast() {
        const core::ImageBuffer img = gradientImage();
        const core::ImageBuffer p = run("posterize", img, {{"red", 2}, {"green", 2}, {"blue", 2}});
        for (const ColorBgra c : p.pixels) {
            QVERIFY(c.r == 0 || c.r == 255);
        }
        const core::ImageBuffer bright = run("brightness-contrast", img, {{"brightness", 50}});
        QVERIFY(bright.at(0, 0).g > img.at(0, 0).g);
        const core::ImageBuffer hue = run("hue-saturation", img, {{"saturation", 0}});
        const ColorBgra c = hue.at(20, 5);
        QVERIFY(c.r == c.g && c.g == c.b);
        QVERIFY(std::abs(int(c.r) - luma(img.at(20, 5))) <= 1); // like Black and White
    }

    void curvesLut() {
        const Lut id = curveLut({0, 0, 255, 255});
        for (int i = 0; i < 256; ++i) {
            QCOMPARE(int(id[std::size_t(i)]), i);
        }
        const Lut s = curveLut({0, 0, 64, 32, 192, 224, 255, 255});
        QVERIFY(s[64] == 32 && s[192] == 224);
        for (int i = 1; i < 256; ++i) {
            QVERIFY(s[std::size_t(i)] >= s[std::size_t(i - 1)]); // monotonic
        }
    }

    void autoLevelStretches() {
        core::ImageBuffer img({16, 16});
        for (int i = 0; i < 256; ++i) {
            const auto v = std::uint8_t(100 + i % 50);
            img.pixels[std::size_t(i)] = {v, v, v, 255};
        }
        const core::ImageBuffer out = run("auto-level", img);
        int lo = 255, hi = 0;
        for (const ColorBgra c : out.pixels) {
            lo = std::min(lo, int(c.r));
            hi = std::max(hi, int(c.r));
        }
        QVERIFY(lo <= 5 && hi >= 250);
    }

    void gaussianBlurKeepsColorAtTransparentEdge() {
        core::ImageBuffer img({20, 20});
        for (int y = 0; y < 20; ++y) {
            for (int x = 0; x < 10; ++x) {
                img.at(x, y) = ColorBgra::fromRgba(255, 0, 0);
            }
        }
        const core::ImageBuffer out = run("gaussian-blur", img, {{"radius", 4}});
        const ColorBgra edge = out.at(10, 10);
        QVERIFY(edge.a > 0 && edge.a < 255);
        QCOMPARE(int(edge.r), 255); // no dark fringes from transparent neighbors
        QCOMPARE(int(edge.g), 0);
        QCOMPARE(maxDiff(run("gaussian-blur", img, {{"radius", 0}}), img), 0);
    }

    void blursSmooth() {
        core::ImageBuffer img({21, 21}, ColorBgra::black());
        img.at(10, 10) = ColorBgra::white();
        for (const char* id : {"gaussian-blur", "box-blur", "motion-blur", "bokeh", "fragment", "radial-blur",
                               "zoom-blur", "surface-blur"}) {
            const core::ImageBuffer out = run(id, img, {{"threshold", 100}});
            QVERIFY2(out.at(10, 10).r < 255 || std::string(id) == "radial-blur" || std::string(id) == "zoom-blur", id);
        }
        // Median removes single outliers
        QCOMPARE(int(run("median", img, {{"radius", 2}}).at(10, 10).r), 0);
    }

    void selectionLimitsEffect() {
        const core::ImageBuffer img = gradientImage(40, 40);
        const core::Selection sel = core::Selection::fromEllipse(10, 10, 30, 30);
        const core::ImageBuffer out = run("invert-colors", img, {}, sel);
        QVERIFY(out.at(0, 0) == img.at(0, 0));
        QVERIFY(out.at(11, 11) == img.at(11, 11)); // corner of the rectangle, outside the ellipse
        QVERIFY(out.at(20, 20) != img.at(20, 20));
    }

    void cancelStopsRun() {
        const core::ImageBuffer img = gradientImage(256, 256);
        std::atomic<bool> cancel{true};
        core::ImageBuffer dst;
        const Effect& e = fx("gaussian-blur");
        QVERIFY(!runEffect(e, img, dst, PropertyValues::defaults(e.schema()), {}, {}, &cancel));
    }

    void threadCountDoesNotChangeResult() {
        const core::ImageBuffer img = gradientImage(97, 131);
        const Effect& e = fx("gaussian-blur");
        PropertyValues v = PropertyValues::defaults(e.schema());
        v.setNumber("radius", 6);
        core::ImageBuffer one, many;
        runEffect(e, img, one, v, {}, {}, nullptr, 1);
        runEffect(e, img, many, v, {}, {}, nullptr, 8);
        QCOMPARE(maxDiff(one, many), 0);
    }

    void applyCreatesHistoryStep() {
        auto doc = core::Document::createBlank({64, 48}, ColorBgra::fromRgba(200, 100, 50));
        const Effect& e = fx("invert-colors");
        QVERIFY(applyEffect(*doc, e, {}, {}));
        QCOMPARE(doc->history().count(), 1);
        QCOMPARE(QString::fromStdString(doc->history().item(0).name()), QStringLiteral("Invert Colors"));
        QCOMPARE(int(doc->layer(0).surface.pixel(5, 5).r), 55);
        doc->undo();
        QCOMPARE(int(doc->layer(0).surface.pixel(5, 5).r), 200);
    }
};

QTEST_GUILESS_MAIN(TestEffects)
#include "tst_effects.moc"
