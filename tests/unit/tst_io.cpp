// SPDX-License-Identifier: GPL-3.0-or-later
// Tests for file formats and file access.
#include <zen/core/Compositor.h>
#include <zen/core/Document.h>
#include <zen/io/FileAccess.h>
#include <zen/io/FileTypeRegistry.h>
#include <zen/io/PaletteFile.h>

#include <QTemporaryDir>
#include <QTest>

#include <cmath>
#include <cstring>

using namespace zen;
using core::ColorBgra;

namespace zen::core {
char* toString(const ColorBgra& c) {
    return qstrdup(QByteArray("BGRA(") + QByteArray::number(c.b) + ',' + QByteArray::number(c.g) + ',' +
                   QByteArray::number(c.r) + ',' + QByteArray::number(c.a) + ')');
}
} // namespace zen::core

namespace {

/// Test image with a gradient and (optionally) a 1 px checkerboard and semi-transparent areas.
/// For lossy formats without the checkerboard: it is the worst case for chroma subsampling
/// and says nothing about the correctness of the codec.
std::unique_ptr<core::Document> makeImage(int w, int h, bool alpha, bool checker = true) {
    std::vector<ColorBgra> px(static_cast<std::size_t>(w * h));
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            const auto r = static_cast<std::uint8_t>(x * 255 / std::max(1, w - 1));
            const auto g = static_cast<std::uint8_t>(y * 255 / std::max(1, h - 1));
            const auto b = static_cast<std::uint8_t>(checker ? ((x + y) % 2 ? 200 : 40) : 128);
            const auto a = static_cast<std::uint8_t>(alpha ? (x * 7 + y * 3) % 256 : 255);
            px[static_cast<std::size_t>(y * w + x)] = ColorBgra::fromRgba(r, g, b, a);
        }
    }
    return io::documentFromPixels({w, h}, px.data(), 96, 96);
}

double meanError(const std::vector<ColorBgra>& a, const std::vector<ColorBgra>& b) {
    double sum = 0;
    for (std::size_t i = 0; i < a.size(); ++i) {
        sum += std::abs(a[i].r - b[i].r) + std::abs(a[i].g - b[i].g) + std::abs(a[i].b - b[i].b);
    }
    return sum / (3.0 * double(a.size()));
}

void put16(io::Bytes& v, std::size_t at, std::uint16_t x) {
    v[at] = x & 0xFF;
    v[at + 1] = x >> 8;
}
void put32(io::Bytes& v, std::size_t at, std::uint32_t x) {
    for (int i = 0; i < 4; ++i) {
        v[at + i] = (x >> (8 * i)) & 0xFF;
    }
}

} // namespace

class TestIo : public QObject {
    Q_OBJECT

private:
    io::FileTypeRegistry m_registry = io::FileTypeRegistry::createDefault();

    const io::FileType& type(const char* id) {
        const io::FileType* t = m_registry.byId(id);
        if (!t) {
            qFatal("Format missing: %s", id);
        }
        return *t;
    }

private slots:
    void pngRoundTripLossless() {
        auto doc = makeImage(300, 270, true);
        doc->setDpi(300, 300);
        const io::Bytes bytes = type("png").save(*doc, {});
        QVERIFY(type("png").matchesSignature(bytes));
        auto loaded = type("png").load(bytes);
        QCOMPARE(loaded->size(), doc->size());
        QVERIFY(core::flatten(*loaded) == core::flatten(*doc));
        QVERIFY(std::abs(loaded->dpiX() - 300.0) < 0.01);
        QCOMPARE(QString::fromStdString(loaded->history().baseName()), QStringLiteral("Open"));
        QVERIFY(!loaded->isModified());
    }

    void pngOpaqueIsSmaller() {
        auto doc = makeImage(64, 64, false);
        const io::Bytes bytes = type("png").save(*doc, {});
        // IHDR: color type 2 (RGB) for opaque images.
        QCOMPARE(int(bytes[25]), 2);
        QVERIFY(core::flatten(*type("png").load(bytes)) == core::flatten(*doc));
    }

    void jpegRoundTripApproximate() {
        auto doc = makeImage(320, 200, false, false);
        doc->setDpi(150, 150);
        const io::Bytes high = type("jpeg").save(*doc, {{"quality", 95}});
        const io::Bytes low = type("jpeg").save(*doc, {{"quality", 20}});
        QVERIFY(low.size() < high.size());
        auto loaded = type("jpeg").load(high);
        QCOMPARE(loaded->size(), doc->size());
        QVERIFY2(meanError(core::flatten(*loaded), core::flatten(*doc)) < 2.0, "JPEG differs too much");
        QVERIFY(std::abs(loaded->dpiX() - 150.0) < 0.5);
        QCOMPARE(loaded->layer(0).surface.pixel(10, 10).a, std::uint8_t(255));
    }

    void jpegFlattensAlphaOnWhite() {
        std::vector<ColorBgra> px(16 * 16, ColorBgra::transparent());
        auto doc = io::documentFromPixels({16, 16}, px.data(), 96, 96);
        auto loaded = type("jpeg").load(type("jpeg").save(*doc, {}));
        const ColorBgra c = loaded->layer(0).surface.pixel(8, 8);
        QVERIFY(c.r > 250 && c.g > 250 && c.b > 250);
    }

    void bmpRoundTrip24And32() {
        auto opaque = makeImage(33, 17, false); // odd width: row padding
        const io::Bytes b24 = type("bmp").save(*opaque, {});
        QCOMPARE(int(b24[28]), 24); // biBitCount
        QVERIFY(core::flatten(*type("bmp").load(b24)) == core::flatten(*opaque));

        auto alpha = makeImage(31, 9, true);
        const io::Bytes b32 = type("bmp").save(*alpha, {});
        QCOMPARE(int(b32[28]), 32);
        QVERIFY(core::flatten(*type("bmp").load(b32)) == core::flatten(*alpha));
    }

    void bmpReadsPalette8Bit() {
        // 3 × 2 pixels, 8 bit with 2 palette colors, rows from bottom to top.
        const std::size_t headerSize = 14 + 40 + 2 * 4;
        io::Bytes v(headerSize + 2 * 4, 0);
        v[0] = 'B';
        v[1] = 'M';
        put32(v, 2, std::uint32_t(v.size()));
        put32(v, 10, std::uint32_t(headerSize));
        put32(v, 14, 40);
        put32(v, 18, 3);
        put32(v, 22, 2);
        put16(v, 26, 1);
        put16(v, 28, 8);
        put32(v, 46, 2); // biClrUsed
        // Palette: 0 = red, 1 = blue (BGR0)
        v[54] = 0x00; v[55] = 0x00; v[56] = 0xFF;
        v[58] = 0xFF; v[59] = 0x00; v[60] = 0x00;
        // bottom row: 0 1 0, top row: 1 1 1
        v[62] = 0; v[63] = 1; v[64] = 0;
        v[66] = 1; v[67] = 1; v[68] = 1;
        auto doc = type("bmp").load(v);
        QCOMPARE(doc->size(), (core::Size{3, 2}));
        QCOMPARE(doc->layer(0).surface.pixel(0, 1), ColorBgra::fromRgba(255, 0, 0));
        QCOMPARE(doc->layer(0).surface.pixel(1, 1), ColorBgra::fromRgba(0, 0, 255));
        QCOMPARE(doc->layer(0).surface.pixel(2, 0), ColorBgra::fromRgba(0, 0, 255));
    }

    void corruptFilesAreRejected_data() {
        QTest::addColumn<QString>("format");
        QTest::addColumn<int>("cut");
        QTest::newRow("png-header") << "png" << 20;
        QTest::newRow("png-data") << "png" << 200;
        QTest::newRow("jpeg-header") << "jpeg" << 30;
        QTest::newRow("bmp-header") << "bmp" << 20;
        QTest::newRow("bmp-data") << "bmp" << 80;
        QTest::newRow("pdn-header") << "pdn" << 30;
        QTest::newRow("pdn-stream") << "pdn" << 1200;
        QTest::newRow("pdn-pixel") << "pdn" << -20;
    }

    void corruptFilesAreRejected() {
        QFETCH(QString, format);
        QFETCH(int, cut);
        const io::FileType& t = type(format.toLatin1().constData());
        io::Bytes bytes = t.save(*makeImage(64, 64, false), {});
        bytes.resize(cut >= 0 ? static_cast<std::size_t>(cut) : bytes.size() - static_cast<std::size_t>(-cut));
        QVERIFY_THROWS_EXCEPTION(io::FormatError, (void)t.load(bytes));
    }

    void bmpRejectsHugeDimensions() {
        io::Bytes v = type("bmp").save(*makeImage(4, 4, false), {});
        put32(v, 18, 100000); // width above the limit
        QVERIFY_THROWS_EXCEPTION(io::FormatError, (void)type("bmp").load(v));
    }

    void pdnReadsReferenceFile() {
        const io::Bytes bytes = io::readFile(ZEN_TEST_DATA_DIR "/pdn/two-layers.pdn");
        QCOMPARE(QString::fromStdString(m_registry.detect(bytes, "x.bin")->info().id), QStringLiteral("pdn"));
        const auto doc = type("pdn").load(bytes);
        QCOMPARE(doc->size(), (core::Size{80, 60}));
        QCOMPARE(doc->layerCount(), 2);
        // layer name as saved by the German Paint.NET that created the reference file
        QCOMPARE(doc->layer(0).name, std::string("Hintergrund"));
        QCOMPARE(doc->layer(1).name, std::string("Oben"));
        QCOMPARE(int(doc->layer(1).opacity), 128);
        QVERIFY(doc->layer(1).blendMode == core::BlendMode::Multiply);
        QCOMPARE(doc->layer(0).surface.pixel(0, 0), ColorBgra::white());
        QCOMPARE(doc->layer(1).surface.pixel(20, 15), ColorBgra::fromRgba(255, 0, 0));
        QCOMPARE(int(doc->layer(1).surface.pixel(70, 50).a), 0);
        QCOMPARE(doc->dpiX(), 96.0);
        QCOMPARE(doc->activeLayerIndex(), 1);
    }

    void pdnReadsAllBlendModes() {
        const auto doc = type("pdn").load(io::readFile(ZEN_TEST_DATA_DIR "/pdn/blend-modes.pdn"));
        QCOMPARE(doc->layerCount(), core::kBlendModeCount);
        for (int i = 0; i < core::kBlendModeCount; ++i) {
            QCOMPARE(int(doc->layer(i).blendMode), i);
        }
    }

    void pdnRoundTrip() {
        auto doc = makeImage(300, 700, true); // several 256 KiB blocks
        core::Layer top;
        top.name = "Layer with ümlaut";
        top.opacity = 77;
        top.visible = false;
        top.blendMode = core::BlendMode::Xor;
        top.surface = core::TiledSurface(doc->size());
        top.surface.fill(ColorBgra::fromRgba(1, 2, 3, 4));
        doc->addLayer(std::move(top));
        doc->setDpi(300, 300);
        const io::Bytes bytes = type("pdn").save(*doc, {});
        if (qEnvironmentVariableIsSet("ZEN_PDN_OUT")) { // file for the cross-check in the original
            io::writeFileAtomic(qEnvironmentVariable("ZEN_PDN_OUT").toStdString(), bytes);
        }
        const auto back = type("pdn").load(bytes);
        QCOMPARE(back->size(), doc->size());
        QCOMPARE(back->layerCount(), 2);
        QCOMPARE(back->layer(1).name, doc->layer(1).name);
        QCOMPARE(int(back->layer(1).opacity), 77);
        QVERIFY(!back->layer(1).visible);
        QVERIFY(back->layer(1).blendMode == core::BlendMode::Xor);
        QCOMPARE(back->dpiX(), 300.0);
        for (int i = 0; i < 2; ++i) {
            std::vector<ColorBgra> a(300 * 700), b(300 * 700);
            doc->layer(i).surface.readRect(core::Rect::fromSize(doc->size()), a.data(), 300);
            back->layer(i).surface.readRect(core::Rect::fromSize(doc->size()), b.data(), 300);
            QVERIFY(a == b);
        }
        // Header: dimensions and thumbnail
        const std::string head(bytes.begin(), bytes.begin() + 200);
        QVERIFY(head.find("width=\"300\" height=\"700\" layers=\"2\"") != std::string::npos);
        QVERIFY(head.find("<thumb png=\"iVBORw0KGgo") != std::string::npos);
    }

    void pdnSurvivesCorruption() {
        // Small fuzzing substitute: every truncation and many bit errors end in FormatError, never in a crash.
        const io::Bytes original = io::readFile(ZEN_TEST_DATA_DIR "/pdn/two-layers.pdn");
        const io::FileType& pdn = type("pdn");
        int rejected = 0;
        for (std::size_t cut = 0; cut < original.size(); cut += 7) {
            io::Bytes b(original.begin(), original.begin() + std::ptrdiff_t(cut));
            try {
                (void)pdn.load(b);
            } catch (const io::FormatError&) {
                ++rejected;
            }
        }
        QVERIFY(rejected > 0);
        std::uint32_t seed = 12345;
        for (int round = 0; round < 3000; ++round) {
            io::Bytes b = original;
            for (int k = 0; k < 3; ++k) {
                seed = seed * 1664525u + 1013904223u;
                const std::size_t at = 7 + seed % (b.size() - 7);
                b[at] = static_cast<std::uint8_t>(b[at] ^ (1u << (seed >> 29)));
            }
            try {
                (void)pdn.load(b);
            } catch (const io::FormatError&) {
            }
        }
    }

    void registryDetection() {
        const io::Bytes png = type("png").save(*makeImage(8, 8, false), {});
        // The signature takes precedence over the extension.
        QCOMPARE(QString::fromStdString(m_registry.detect(png, "wrong.jpg")->info().id), QStringLiteral("png"));
        QCOMPARE(QString::fromStdString(m_registry.byExtension(".JPG")->info().id), QStringLiteral("jpeg"));
        QCOMPARE(QString::fromStdString(m_registry.byPath("a/b/Image.JFIF")->info().id), QStringLiteral("jpeg"));
        QVERIFY(m_registry.byExtension("xyz") == nullptr);
        const io::Bytes junk(64, 0x42);
        QVERIFY(m_registry.detect(junk, "file.unknown") == nullptr);
    }

    void atomicWriteAndRead() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const std::filesystem::path path = dir.filePath(QStringLiteral("image.png")).toStdString();
        const io::Bytes first{1, 2, 3};
        io::writeFileAtomic(path, first);
        QVERIFY(io::readFile(path) == first);
        const io::Bytes second{4, 5};
        io::writeFileAtomic(path, second);
        QVERIFY(io::readFile(path) == second);
        // No leftover temporary files.
        QCOMPARE(QDir(dir.path()).entryList(QDir::Files).size(), 1);
        QVERIFY_THROWS_EXCEPTION(io::FormatError, io::writeFileAtomic(dir.filePath("nodir/x.png").toStdString(), first));
        QVERIFY_THROWS_EXCEPTION(io::FormatError, (void)io::readFile(dir.filePath("missing.png").toStdString()));
    }

    // --- Palettes (EDIT-17) --------------------------------------------------------------------

    void paletteParse() {
        const auto colors = io::parsePalette("\xef\xbb\xbf; Comment\r\nFFFF0000\r\n  80 00FF00 ; invalid\n"
                                             "8000FF00 ; semi-transparent green\n0000ff\n\nzzzzzzzz\n");
        QCOMPARE(int(colors.size()), io::kPaletteSize);
        QVERIFY(colors[0] == core::ColorBgra::fromRgba(255, 0, 0));
        QVERIFY(colors[1] == core::ColorBgra::fromRgba(0, 255, 0, 0x80));
        QVERIFY(colors[2] == core::ColorBgra::fromRgba(0, 0, 255)); // RRGGBB = opaque
        QVERIFY(colors[3] == core::ColorBgra::white());               // padded
        QVERIFY_THROWS_EXCEPTION(std::runtime_error, (void)io::parsePalette("; comment only\n"));
        std::string many;
        for (int i = 0; i < 120; ++i) {
            many += "FF102030\n";
        }
        QCOMPARE(int(io::parsePalette(many).size()), io::kPaletteSize);
    }

    void paletteRoundTrip() {
        std::vector<core::ColorBgra> colors;
        for (int i = 0; i < io::kPaletteSize; ++i) {
            colors.push_back(core::ColorBgra::fromRgba(std::uint8_t(i), std::uint8_t(255 - i), std::uint8_t(i * 2),
                                                       std::uint8_t(128 + i)));
        }
        const std::string text = io::formatPalette(colors);
        QVERIFY(text.find("FF") != std::string::npos);
        QVERIFY(io::parsePalette(text) == colors);
        QTemporaryDir dir;
        const std::filesystem::path path = dir.filePath(QStringLiteral("palette.txt")).toStdString();
        io::writePaletteFile(path, colors);
        QVERIFY(io::readPaletteFile(path) == colors);
    }
};

QTEST_APPLESS_MAIN(TestIo)
#include "tst_io.moc"
