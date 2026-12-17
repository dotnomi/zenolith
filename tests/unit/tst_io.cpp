// SPDX-License-Identifier: GPL-3.0-or-later
// Tests for file formats and file access.
#include <zen/core/Compositor.h>
#include <zen/io/FileAccess.h>
#include <zen/io/FileTypeRegistry.h>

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
    }

    void corruptFilesAreRejected() {
        QFETCH(QString, format);
        QFETCH(int, cut);
        const io::FileType& t = type(format.toLatin1().constData());
        io::Bytes bytes = t.save(*makeImage(64, 64, false), {});
        bytes.resize(static_cast<std::size_t>(cut));
        QVERIFY_THROWS_EXCEPTION(io::FormatError, (void)t.load(bytes));
    }

    void bmpRejectsHugeDimensions() {
        io::Bytes v = type("bmp").save(*makeImage(4, 4, false), {});
        put32(v, 18, 100000); // width above the limit
        QVERIFY_THROWS_EXCEPTION(io::FormatError, (void)type("bmp").load(v));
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
};

QTEST_APPLESS_MAIN(TestIo)
#include "tst_io.moc"
