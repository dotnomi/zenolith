// SPDX-License-Identifier: GPL-3.0-or-later
// Tests for file formats and file access.
#include <zen/core/Compositor.h>
#include <zen/core/Document.h>
#include <zen/io/FileAccess.h>
#include <zen/io/FileTypeRegistry.h>
#include <zen/io/PaletteFile.h>

#include <QDir>
#include <QFile>
#include <QTemporaryDir>
#include <QTest>

#include <algorithm>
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

/// Equal except for the color of fully transparent pixels (codecs may discard it).
bool sameVisible(const std::vector<ColorBgra>& a, const std::vector<ColorBgra>& b) {
    if (a.size() != b.size()) {
        return false;
    }
    for (std::size_t i = 0; i < a.size(); ++i) {
        if (a[i].a != b[i].a || (a[i].a != 0 && (a[i].r != b[i].r || a[i].g != b[i].g || a[i].b != b[i].b))) {
            return false;
        }
    }
    return true;
}

/// Image with exactly `colors` colors (optionally with fully transparent pixels).
std::unique_ptr<core::Document> makePaletteImage(int w, int h, int colors, bool transparent) {
    std::vector<ColorBgra> px(static_cast<std::size_t>(w * h));
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            const int i = (x * 7 + y * 13) % colors;
            ColorBgra c = ColorBgra::fromRgba(std::uint8_t(i * 37), std::uint8_t(255 - i * 11), std::uint8_t(i * 101 % 256));
            if (transparent && (x + y) % 5 == 0) {
                c = ColorBgra{0, 0, 0, 0};
            }
            px[static_cast<std::size_t>(y * w + x)] = c;
        }
    }
    return io::documentFromPixels({w, h}, px.data(), 96, 96);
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

/// Small EXIF block (big endian): Make = "Test", Orientation = `orientation`.
io::Bytes makeExif(int orientation) {
    io::Bytes e{'M', 'M', 0, 42, 0, 0, 0, 8, // header, IFD0 at 8
                0, 2,                         // two entries
                0x01, 0x0F, 0, 2, 0, 0, 0, 5, 0, 0, 0, 38, // Make, ASCII, 5 chars from 38
                0x01, 0x12, 0, 3, 0, 0, 0, 1, 0, std::uint8_t(orientation), 0, 0, // Orientation
                0, 0, 0, 0,                   // no further IFD
                'T', 'e', 's', 't', 0};
    return e;
}

io::Bytes readFile(const char* path) {
    QFile f(QString::fromUtf8(path));
    if (!f.open(QIODevice::ReadOnly)) {
        return {};
    }
    const QByteArray b = f.readAll();
    return io::Bytes(b.begin(), b.end());
}

} // namespace

/// The newer formats are optional at build time (JPEG XR is missing on Arch), and HEIC/AVIF need an
/// encoder plugin of libheif (x265, aom), which not every system has.
#define FORMAT_OR_SKIP(var, id)                                                                                        \
    const io::FileType* var##Found = m_registry.byId(id);                                                             \
    if (var##Found == nullptr) {                                                                                       \
        QSKIP("Format not built (library missing)");                                                                   \
    }                                                                                                                  \
    if (!var##Found->info().canSave) {                                                                                 \
        QSKIP("No encoder for this format installed");                                                                 \
    }                                                                                                                  \
    const io::FileType& var = *var##Found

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
    void metadataRoundTrips_data() {
        QTest::addColumn<QString>("id");
        QTest::addColumn<bool>("exif");
        QTest::addColumn<bool>("xmp");
        QTest::newRow("png") << "png" << true << true;
        QTest::newRow("jpeg") << "jpeg" << true << true;
        QTest::newRow("tiff") << "tiff" << false << true;
        QTest::newRow("webp") << "webp" << true << true;
        QTest::newRow("avif") << "avif" << true << true;
        QTest::newRow("heic") << "heic" << true << true;
        QTest::newRow("jxl") << "jxl" << true << true;
#ifdef ZEN_JXR_READS_XMP
        QTest::newRow("jxr") << "jxr" << false << true;
#else
        QTest::newRow("jxr") << "jxr" << false << false; // older jxrlib cannot read XMP
#endif
        QTest::newRow("pdn") << "pdn" << false << false;
    }

    void metadataRoundTrips() {
        QFETCH(QString, id);
        QFETCH(bool, exif);
        QFETCH(bool, xmp);
        const io::Bytes icc = readFile("/usr/share/color/icc/colord/AdobeRGB1998.icc");
        if (icc.empty()) {
            QSKIP("AdobeRGB1998.icc not installed");
        }
        auto doc = makeImage(40, 30, false, false);
        core::ImageMetadata meta;
        meta.iccProfile = icc;
        meta.exif = makeExif(1);
        meta.xmp = R"(<x:xmpmeta xmlns:x="adobe:ns:meta/"><rdf:RDF/></x:xmpmeta>)";
        doc->setMetadata(meta);
        FORMAT_OR_SKIP(t, id.toUtf8().constData());
        const io::Bytes bytes = t.save(*doc, {});
        auto loaded = t.load(bytes);
        QVERIFY(loaded->metadata().iccProfile == icc);
        QCOMPARE(loaded->metadata().exif == meta.exif, exif);
        QCOMPARE(loaded->metadata().xmp == meta.xmp, xmp);
        QVERIFY(QString::fromStdString(core::iccDescription(icc)).contains(QStringLiteral("Adobe")));
        // For cross-checking with other programs: ZEN_METADATA_DIR=<folder>
        const QByteArray dir = qgetenv("ZEN_METADATA_DIR");
        if (!dir.isEmpty()) {
            QFile f(QString::fromUtf8(dir) + QStringLiteral("/meta.") + QString::fromStdString(t.info().extensions.front()));
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write(reinterpret_cast<const char*>(bytes.data()), qint64(bytes.size()));
        }
    }

    void exifOrientationIsApplied() {
        // 3×2 with unique pixels, saved with "display rotated 90° clockwise" (6)
        std::vector<ColorBgra> px;
        for (int i = 0; i < 6; ++i) {
            px.push_back(ColorBgra::fromRgba(std::uint8_t(i * 40), 0, 0));
        }
        auto doc = io::documentFromPixels({3, 2}, px.data(), 72, 96);
        core::ImageMetadata meta;
        meta.exif = makeExif(6);
        doc->setMetadata(meta);
        const io::Bytes bytes = type("png").save(*doc, {});
        auto loaded = type("png").load(bytes);
        QCOMPARE(loaded->size(), (core::Size{2, 3}));
        const auto& s = loaded->layer(0).surface;
        // Top right now holds the former top-left pixel, bottom left the former bottom-right one
        QCOMPARE(s.pixel(1, 0), px[0]);
        QCOMPARE(s.pixel(0, 0), px[3]);
        QCOMPARE(s.pixel(0, 2), px[5]);
        QCOMPARE(core::exifOrientation(loaded->metadata().exif), 1);
        QVERIFY(std::abs(loaded->dpiX() - 96.0) < 0.1); // pHYs rounds to pixels per meter
        QVERIFY(std::abs(loaded->dpiY() - 72.0) < 0.1);
        // All eight orientations yield a permutation with the matching size
        for (int o = 1; o <= 8; ++o) {
            std::vector<ColorBgra> p = px;
            core::Size size{3, 2};
            io::applyExifOrientation(p, size, o);
            QCOMPARE(size, o >= 5 ? (core::Size{2, 3}) : (core::Size{3, 2}));
            std::vector<ColorBgra> sorted = p;
            std::ranges::sort(sorted, {}, [](ColorBgra c) { return c.r; });
            QVERIFY(sorted == px);
        }
    }

    void foreignProfilesAreDropped() {
        // A grayscale profile does not fit RGB pixels and is dropped on open
        io::Bytes gray(132, 0);
        std::memcpy(gray.data() + 16, "GRAY", 4);
        std::memcpy(gray.data() + 36, "acsp", 4);
        std::vector<ColorBgra> px(4, ColorBgra::white());
        core::ImageMetadata meta;
        meta.iccProfile = gray;
        auto doc = io::documentFromPixels({2, 2}, std::move(px), 96, 96, meta);
        QVERIFY(doc->metadata().iccProfile.empty());
    }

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

    void losslessRoundTrips_data() {
        QTest::addColumn<QString>("format");
        QTest::addColumn<int>("bitDepth");
        QTest::addColumn<bool>("alpha");
        QTest::addColumn<QString>("extra");
        QTest::newRow("png-32") << "png" << 1 << true << "";
        QTest::newRow("png-24") << "png" << 2 << false << "";
        QTest::newRow("png-auto-interlaced") << "png" << 0 << true << "interlace";
        QTest::newRow("bmp-32") << "bmp" << 1 << true << "";
        QTest::newRow("tga-32-rle") << "tga" << 1 << true << "";
        QTest::newRow("tga-32-raw") << "tga" << 1 << true << "norle";
        QTest::newRow("tga-24") << "tga" << 2 << false << "";
        QTest::newRow("tiff-32") << "tiff" << 1 << true << "";
        QTest::newRow("tiff-24") << "tiff" << 2 << false << "";
        QTest::newRow("webp-lossless") << "webp" << -1 << true << "lossless";
        QTest::newRow("avif-lossless") << "avif" << -1 << true << "lossless";
        QTest::newRow("jxl-lossless") << "jxl" << -1 << true << "lossless";
        QTest::newRow("jxr-32-q100") << "jxr" << 1 << true << "q100";
        QTest::newRow("jxr-24-q100") << "jxr" << 2 << false << "q100";
    }

    void losslessRoundTrips() {
        QFETCH(QString, format);
        QFETCH(int, bitDepth);
        QFETCH(bool, alpha);
        QFETCH(QString, extra);
        FORMAT_OR_SKIP(t, format.toLatin1().constData());
        auto doc = makeImage(67, 41, alpha);
        doc->setDpi(150, 150);
        io::PropertyValues opts;
        if (bitDepth >= 0) {
            opts.setNumber("bitDepth", bitDepth);
        }
        if (extra == "interlace") {
            opts.setNumber("interlace", 1);
        } else if (extra == "norle") {
            opts.setNumber("rle", 0);
        } else if (extra == "lossless") {
            opts.setNumber("lossless", 1);
        } else if (extra == "q100") {
            opts.setNumber("quality", 100); // JPEG XR: lossless
        }
        const io::Bytes bytes = t.save(*doc, opts);
        QCOMPARE(m_registry.detect(bytes, "x." + t.info().extensions.front()), &t);
        auto loaded = t.load(bytes);
        QCOMPARE(loaded->size(), doc->size());
        QVERIFY(sameVisible(core::flatten(*loaded), core::flatten(*doc)));
        if (format == "png" || format == "tiff" || format == "bmp") {
            QVERIFY(std::abs(loaded->dpiX() - 150.0) < 0.5);
        }
    }

    void indexedRoundTrips_data() {
        QTest::addColumn<QString>("format");
        QTest::addColumn<int>("bitDepth"); // entry of the bit depth choice (−1: GIF without a choice)
        QTest::addColumn<int>("colors");
        QTest::addColumn<bool>("transparent");
        QTest::newRow("png-8") << "png" << 3 << 200 << true;
        QTest::newRow("png-4") << "png" << 4 << 15 << true;
        QTest::newRow("png-2") << "png" << 5 << 3 << true;
        QTest::newRow("png-1") << "png" << 6 << 2 << false;
        QTest::newRow("png-auto-palette") << "png" << 0 << 40 << true;
        QTest::newRow("bmp-8") << "bmp" << 3 << 256 << false;
        QTest::newRow("bmp-4") << "bmp" << 4 << 16 << false;
        QTest::newRow("bmp-1") << "bmp" << 5 << 2 << false;
        QTest::newRow("tiff-8") << "tiff" << 3 << 256 << false;
        QTest::newRow("tiff-4") << "tiff" << 4 << 16 << false;
        QTest::newRow("tiff-1") << "tiff" << 5 << 2 << false;
        QTest::newRow("gif-transparent") << "gif" << -1 << 255 << true;
        QTest::newRow("gif-256") << "gif" << -1 << 256 << false;
        QTest::newRow("gif-2") << "gif" << -1 << 2 << false;
    }

    void indexedRoundTrips() {
        QFETCH(QString, format);
        QFETCH(int, bitDepth);
        QFETCH(int, colors);
        QFETCH(bool, transparent);
        const io::FileType& t = type(format.toLatin1().constData());
        auto doc = makePaletteImage(123, 77, colors, transparent);
        io::PropertyValues opts;
        if (bitDepth >= 0) {
            opts.setNumber("bitDepth", bitDepth);
        }
        const io::Bytes bytes = t.save(*doc, opts);
        auto loaded = t.load(bytes);
        QVERIFY(sameVisible(core::flatten(*loaded), core::flatten(*doc)));
        // Palette is much smaller than 32 bit
        QVERIFY(bytes.size() < std::size_t(123 * 77 * 2));
    }

    void gifLzwHandlesFullTable() {
        // Noise with 256 colors: many clear codes and full 12-bit tables
        std::vector<ColorBgra> px(400 * 300);
        std::uint32_t seed = 12345;
        for (auto& c : px) {
            seed = seed * 1664525u + 1013904223u;
            const auto i = std::uint8_t(seed >> 24);
            c = ColorBgra::fromRgba(i, std::uint8_t(i * 3), std::uint8_t(255 - i));
        }
        auto doc = io::documentFromPixels({400, 300}, px.data(), 96, 96);
        const io::Bytes bytes = type("gif").save(*doc, {});
        QVERIFY(core::flatten(*type("gif").load(bytes)) == core::flatten(*doc));
    }

    void quantizedFormatsStayClose_data() {
        QTest::addColumn<QString>("format");
        QTest::addColumn<int>("quantizer");
        QTest::addColumn<int>("dither");
        QTest::newRow("gif-octree") << "gif" << 1 << 7;
        QTest::newRow("gif-median") << "gif" << 0 << 7;
        QTest::newRow("gif-no-dithering") << "gif" << 1 << 0;
        QTest::newRow("png-8-median") << "png" << 0 << 8;
    }

    void quantizedFormatsStayClose() {
        QFETCH(QString, format);
        QFETCH(int, quantizer);
        QFETCH(int, dither);
        const io::FileType& t = type(format.toLatin1().constData());
        auto doc = makeImage(160, 120, false, false); // smooth gradient with many colors
        io::PropertyValues opts{{"quantizer", quantizer}, {"dither", dither}};
        if (format == "png") {
            opts.setNumber("bitDepth", 3);
        }
        auto loaded = t.load(t.save(*doc, opts));
        const double err = meanError(core::flatten(*loaded), core::flatten(*doc));
        QVERIFY2(err < 6.0, qPrintable(QStringLiteral("mean error %1").arg(err)));
    }

    void jpegChromaSubsampling() {
        auto doc = makeImage(128, 128, false, true);
        const io::Bytes full = type("jpeg").save(*doc, {{"subsampling", 0}});
        const io::Bytes half = type("jpeg").save(*doc, {{"subsampling", 3}});
        QVERIFY(half.size() < full.size());
        // SOF0: luminance sampling factors (4:4:4 → 0x11, 4:2:0 → 0x22)
        auto lumaFactor = [](const io::Bytes& b) {
            for (std::size_t i = 0; i + 12 < b.size(); ++i) {
                if (b[i] == 0xFF && (b[i + 1] == 0xC0 || b[i + 1] == 0xC2)) {
                    return int(b[i + 11]);
                }
            }
            return -1;
        };
        QCOMPARE(lumaFactor(full), 0x11);
        QCOMPARE(lumaFactor(half), 0x22);
    }

    void lossyIsSmallerAndClose_data() {
        QTest::addColumn<QString>("format");
        QTest::newRow("webp") << "webp";
        QTest::newRow("avif") << "avif";
        QTest::newRow("heic") << "heic";
        QTest::newRow("jxl") << "jxl";
        QTest::newRow("jxr") << "jxr";
    }

    void lossyIsSmallerAndClose() {
        QFETCH(QString, format);
        FORMAT_OR_SKIP(t, format.toLatin1().constData());
        // Gradient with slight noise (like a photo)
        std::vector<ColorBgra> px(160 * 120);
        std::uint32_t seed = 7;
        for (int y = 0; y < 120; ++y) {
            for (int x = 0; x < 160; ++x) {
                seed = seed * 1664525u + 1013904223u;
                const int n = int(seed >> 29) - 4;
                px[std::size_t(y * 160 + x)] = ColorBgra::fromRgba(std::uint8_t(std::clamp(x + n, 0, 255)),
                                                                   std::uint8_t(std::clamp(y * 2 + n, 0, 255)), 128);
            }
        }
        auto doc = io::documentFromPixels({160, 120}, px.data(), 96, 96);
        const io::Bytes lossy = t.save(*doc, {{"quality", 80}});
        const io::Bytes lossless = t.save(*doc, {{"lossless", 1}});
        QVERIFY(lossy.size() < lossless.size());
        QVERIFY(meanError(core::flatten(*t.load(lossy)), core::flatten(*doc)) < 4.0);
    }

    void ddsAllFormatsRoundTrip() {
        const io::FileType& t = type("dds");
        auto doc = makeImage(37, 23, true, false); // odd size: edge blocks
        const auto original = core::flatten(*doc);
        std::vector<std::string> formats;
        for (const auto& p : t.saveOptions()) {
            if (p.id == "format") {
                formats = p.choices;
            }
        }
        QCOMPARE(int(formats.size()), 30);
        for (std::size_t i = 0; i < formats.size(); ++i) {
            const QString name = QString::fromStdString(formats[i]);
            if (name.startsWith(QStringLiteral("BC6H"))) {
                QVERIFY_THROWS_EXCEPTION(io::FormatError, (void)t.save(*doc, {{"format", double(i)}}));
                continue;
            }
            const io::Bytes bytes = t.save(*doc, {{"format", double(i)}});
            auto loaded = t.load(bytes);
            QCOMPARE(loaded->size(), doc->size());
            const auto px = core::flatten(*loaded);
            // Error only over the channels the format stores
            const bool rgb = !name.startsWith(QStringLiteral("BC4")) && !name.startsWith(QStringLiteral("BC5")) &&
                             !name.startsWith(QStringLiteral("R8")) && !name.startsWith(QStringLiteral("R32"));
            if (rgb) {
                double err = 0;
                for (std::size_t k = 0; k < px.size(); ++k) {
                    if (original[k].a < 128 && name.startsWith(QStringLiteral("BC1"))) {
                        continue; // BC1: only 1 bit alpha
                    }
                    err += std::abs(px[k].r - original[k].r) + std::abs(px[k].g - original[k].g) +
                           std::abs(px[k].b - original[k].b);
                }
                err /= 3.0 * double(px.size());
                const double limit = name.contains(QStringLiteral("4G4")) ? 9.0 : 6.0;
                QVERIFY2(err < limit, qPrintable(name + QStringLiteral(": %1").arg(err)));
            }
        }
    }

    void ddsCubeMapAndMipmaps() {
        const io::FileType& t = type("dds");
        auto cross = makeImage(64, 48, false); // horizontal cross, faces 16 × 16
        const io::Bytes cube = t.save(*cross, {{"cubemap", 1}});
        auto loaded = t.load(cube);
        QCOMPARE(loaded->size(), (core::Size{64, 48}));
        // The six faces come back exactly
        const auto a = core::flatten(*cross), b = core::flatten(*loaded);
        for (auto [col, row] : {std::pair{1, 0}, {0, 1}, {1, 1}, {2, 1}, {3, 1}, {1, 2}}) {
            for (int y = 0; y < 16; ++y) {
                for (int x = 0; x < 16; ++x) {
                    const std::size_t i = std::size_t((row * 16 + y) * 64 + col * 16 + x);
                    QCOMPARE(b[i], a[i]);
                }
            }
        }
        QVERIFY_THROWS_EXCEPTION(io::FormatError, (void)t.save(*makeImage(50, 50, false), {{"cubemap", 1}}));

        auto img = makeImage(64, 32, true);
        const io::Bytes plain = t.save(*img, {});
        const io::Bytes mips = t.save(*img, {{"mipmaps", 1}});
        // 64×32 + 32×16 + … + 1×1 at 4 bytes per pixel
        QCOMPARE(mips.size() - plain.size(), std::size_t((32 * 16 + 16 * 8 + 8 * 4 + 4 * 2 + 2 * 1 + 1 * 1) * 4));
        QCOMPARE(int(mips[28]), 7); // mip levels in the header
        QVERIFY(core::flatten(*t.load(mips)) == core::flatten(*img));
    }

    void tgaReadsTopDownAndGray() {
        // 2 × 2, type 3 (grayscale), origin top left
        io::Bytes v{0, 0, 3, 0, 0, 0, 0, 0, 0, 0, 0, 0, 2, 0, 2, 0, 8, 0x20, 10, 20, 30, 40};
        auto doc = type("tga").load(v);
        QCOMPARE(doc->layer(0).surface.pixel(0, 0), ColorBgra::fromRgba(10, 10, 10));
        QCOMPARE(doc->layer(0).surface.pixel(1, 1), ColorBgra::fromRgba(40, 40, 40));
    }

    /// Writes sample files of all formats and bit depths to ZEN_IO_EXPORT (cross-check with
    /// other decoders); skipped without the variable.
    void exportSamples() {
        const QByteArray dir = qgetenv("ZEN_IO_EXPORT");
        if (dir.isEmpty()) {
            QSKIP("ZEN_IO_EXPORT not set");
        }
        const bool opaque = qEnvironmentVariableIsSet("ZEN_IO_EXPORT_OPAQUE");
        auto photo = makeImage(97, 61, !opaque, !opaque);
        for (const auto& t : m_registry.all()) {
            std::vector<std::pair<std::string, io::PropertyValues>> variants{{"default", {}}};
            for (const auto& p : t->saveOptions()) {
                if (p.id == "bitDepth") {
                    for (std::size_t i = 1; i <= p.choices.size() - 1; ++i) {
                        variants.push_back({"depth" + std::to_string(i), {{"bitDepth", double(i)}}});
                    }
                }
                if (p.id == "format") {
                    for (std::size_t i = 0; i < p.choices.size(); ++i) {
                        if (p.choices[i].starts_with("BC6H")) {
                            continue;
                        }
                        variants.push_back({"format" + std::to_string(i), {{"format", double(i)}}});
                    }
                }
            }
            for (const auto& [name, opts] : variants) {
                const io::Bytes b = t->save(*photo, opts);
                io::writeFileAtomic(std::string(dir.constData()) + "/" + t->info().id + "-" + name + "." +
                                        t->info().extensions.front(),
                                    b);
            }
        }
        io::writeFileAtomic(std::string(dir.constData()) + "/reference.png", type("png").save(*photo, {{"bitDepth", 1}}));
    }

    /// Reads all files from ZEN_IO_IMPORT and stores them as PNG next to them (cross-check).
    void importSamples() {
        const QByteArray dir = qgetenv("ZEN_IO_IMPORT");
        if (dir.isEmpty()) {
            QSKIP("ZEN_IO_IMPORT not set");
        }
        QDir d(QString::fromLocal8Bit(dir));
        for (const QString& name : d.entryList(QDir::Files)) {
            if (name.endsWith(QStringLiteral(".out.png"))) {
                continue;
            }
            const std::string path = d.filePath(name).toStdString();
            try {
                const io::Bytes bytes = io::readFile(path);
                const io::FileType* t = m_registry.detect(bytes, path);
                QVERIFY2(t, qPrintable(name));
                auto doc = t->load(bytes);
                io::writeFileAtomic(path + ".out.png", type("png").save(*doc, {{"bitDepth", 1}}));
            } catch (const std::exception& e) {
                qWarning("%s: %s", qPrintable(name), e.what());
            }
        }
    }

    void bmpReadsRle8() {
        // 4 × 2, RLE8, palette red/green/blue; bottom row: 3× green, 1× blue;
        // top row: uncompressed red, green, blue (+ padding byte), pixel 4 skipped
        const io::Bytes rle{3, 1, 1, 2, 0, 0, 0, 3, 0, 1, 2, 0, 0, 1};
        const std::size_t offset = 14 + 40 + 3 * 4;
        io::Bytes v(offset, 0);
        v[0] = 'B';
        v[1] = 'M';
        put32(v, 10, std::uint32_t(offset));
        put32(v, 14, 40);
        put32(v, 18, 4);
        put32(v, 22, 2);
        put16(v, 26, 1);
        put16(v, 28, 8);
        put32(v, 30, 1); // BI_RLE8
        put32(v, 46, 3);
        v[54 + 2] = 0xFF;          // red (BGR0)
        v[58 + 1] = 0xFF;          // green
        v[62 + 0] = 0xFF;          // blue
        v.insert(v.end(), rle.begin(), rle.end());
        put32(v, 2, std::uint32_t(v.size()));
        auto doc = type("bmp").load(v);
        const auto& s = doc->layer(0).surface;
        QCOMPARE(s.pixel(0, 1), ColorBgra::fromRgba(0, 255, 0));
        QCOMPARE(s.pixel(3, 1), ColorBgra::fromRgba(0, 0, 255));
        QCOMPARE(s.pixel(0, 0), ColorBgra::fromRgba(255, 0, 0));
        QCOMPARE(s.pixel(2, 0), ColorBgra::fromRgba(0, 0, 255));
        QCOMPARE(s.pixel(3, 0).a, std::uint8_t(0));
        QCOMPARE(QString::fromStdString(m_registry.byPath("alt.rle")->info().id), QStringLiteral("bmp"));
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
        QTest::newRow("gif-header") << "gif" << 10;
        QTest::newRow("gif-data") << "gif" << 900;
        QTest::newRow("tga-header") << "tga" << 12;
        QTest::newRow("tga-data") << "tga" << 300;
        QTest::newRow("tiff-header") << "tiff" << 6;
        QTest::newRow("webp-header") << "webp" << 20;
        QTest::newRow("webp-data") << "webp" << 200;
        QTest::newRow("avif-header") << "avif" << 30;
        QTest::newRow("heic-header") << "heic" << 30;
        QTest::newRow("jxl-header") << "jxl" << 10;
        QTest::newRow("jxl-data") << "jxl" << 60;
        QTest::newRow("jxr-header") << "jxr" << 30;
        QTest::newRow("dds-header") << "dds" << 60;
        QTest::newRow("dds-data") << "dds" << 1000;
    }

    void corruptFilesAreRejected() {
        QFETCH(QString, format);
        QFETCH(int, cut);
        FORMAT_OR_SKIP(t, format.toLatin1().constData());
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
        for (const char* id : {"gif", "tiff", "webp", "dds", "avif", "heic", "jxl", "jxr"}) {
            const io::FileType* found = m_registry.byId(id);
            if (found == nullptr || !found->info().canSave) {
                continue; // not built, or libheif without encoder plugin
            }
            const io::Bytes b = type(id).save(*makeImage(8, 8, false), {});
            QCOMPARE(QString::fromStdString(m_registry.detect(b, "no.extension")->info().id), QString::fromLatin1(id));
        }
        QCOMPARE(QString::fromStdString(m_registry.byPath("image.TGA")->info().id), QStringLiteral("tga"));
        QCOMPARE(QString::fromStdString(m_registry.byPath("image.tif")->info().id), QStringLiteral("tiff"));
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
