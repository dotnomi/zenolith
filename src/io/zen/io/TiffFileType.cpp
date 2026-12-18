// SPDX-License-Identifier: GPL-3.0-or-later
// TIFF via libtiff with in-memory I/O.
// Reading: first image via the RGBA interface (all color models and compressions libtiff
// knows); resolution from XResolution/YResolution.
// Writing like the original's dialog: 32/24 bit or palette with 8/4/1 bit, LZW-compressed ⚠︎.
#include <zen/core/Compositor.h>
#include <zen/io/FileTypeRegistry.h>
#include <zen/io/SaveOptions.h>

#include <algorithm>
#include <cstring>
#include <new>

#include <tiffio.h>

namespace zen::io {

namespace {

const std::vector<int> kDepths{32, 24, 8, 4, 1};

/// Data source or sink for TIFFClientOpen.
struct MemoryFile {
    const std::uint8_t* readData = nullptr;
    std::size_t readSize = 0;
    Bytes* writeData = nullptr;
    std::size_t pos = 0;

    [[nodiscard]] std::size_t size() const { return writeData ? writeData->size() : readSize; }
};

tsize_t memRead(thandle_t h, tdata_t buf, tsize_t size) {
    auto* f = static_cast<MemoryFile*>(h);
    if (f->readData == nullptr || f->pos >= f->readSize) {
        return 0;
    }
    const std::size_t n = std::min<std::size_t>(std::size_t(size), f->readSize - f->pos);
    std::memcpy(buf, f->readData + f->pos, n);
    f->pos += n;
    return tsize_t(n);
}

tsize_t memWrite(thandle_t h, tdata_t buf, tsize_t size) {
    auto* f = static_cast<MemoryFile*>(h);
    if (f->writeData == nullptr) {
        return 0;
    }
    const std::size_t n = std::size_t(size);
    try {
        if (f->pos + n > f->writeData->size()) {
            f->writeData->resize(f->pos + n);
        }
    } catch (const std::bad_alloc&) {
        return 0;
    }
    std::memcpy(f->writeData->data() + f->pos, buf, n);
    f->pos += n;
    return size;
}

toff_t memSeek(thandle_t h, toff_t off, int whence) {
    auto* f = static_cast<MemoryFile*>(h);
    std::size_t base = 0;
    if (whence == SEEK_CUR) {
        base = f->pos;
    } else if (whence == SEEK_END) {
        base = f->size();
    }
    const std::size_t target = base + std::size_t(off);
    if (f->writeData == nullptr && target > f->readSize) {
        return toff_t(-1);
    }
    f->pos = target;
    return toff_t(f->pos);
}

int memClose(thandle_t /*h*/) { return 0; }
toff_t memSize(thandle_t h) { return toff_t(static_cast<MemoryFile*>(h)->size()); }
int memMap(thandle_t /*h*/, tdata_t* /*base*/, toff_t* /*size*/) { return 0; }
void memUnmap(thandle_t /*h*/, tdata_t /*base*/, toff_t /*size*/) {}

/// Collect libtiff error messages per thread instead of printing them to stderr.
thread_local std::string g_tiffError;

void errorHandler(const char* /*module*/, const char* fmt, va_list ap) {
    char buffer[512];
    std::vsnprintf(buffer, sizeof buffer, fmt, ap);
    g_tiffError = buffer;
}

void warningHandler(const char* /*module*/, const char* /*fmt*/, va_list /*ap*/) {}

struct TiffHandle {
    TIFF* tif = nullptr;
    ~TiffHandle() {
        if (tif != nullptr) {
            TIFFClose(tif);
        }
    }
};

void installHandlers() {
    TIFFSetErrorHandler(errorHandler);
    TIFFSetWarningHandler(warningHandler);
}

/// Common case of 8-bit RGB/RGBA without tiles: read directly so alpha stays exact.
bool readDirect(TIFF* t, std::uint32_t w, std::uint32_t h, std::vector<core::ColorBgra>& pixels) {
    std::uint16_t bits = 0, samples = 0, photometric = 0, planar = PLANARCONFIG_CONTIG;
    TIFFGetFieldDefaulted(t, TIFFTAG_BITSPERSAMPLE, &bits);
    TIFFGetFieldDefaulted(t, TIFFTAG_SAMPLESPERPIXEL, &samples);
    TIFFGetFieldDefaulted(t, TIFFTAG_PLANARCONFIG, &planar);
    std::uint16_t orientation = ORIENTATION_TOPLEFT;
    TIFFGetFieldDefaulted(t, TIFFTAG_ORIENTATION, &orientation);
    if (!TIFFGetField(t, TIFFTAG_PHOTOMETRIC, &photometric) || photometric != PHOTOMETRIC_RGB || bits != 8 ||
        (samples != 3 && samples != 4) || planar != PLANARCONFIG_CONTIG || TIFFIsTiled(t) ||
        orientation != ORIENTATION_TOPLEFT) {
        return false;
    }
    bool associated = false;
    if (samples == 4) {
        std::uint16_t count = 0;
        std::uint16_t* extra = nullptr;
        if (TIFFGetField(t, TIFFTAG_EXTRASAMPLES, &count, &extra) && count > 0) {
            associated = extra[0] == EXTRASAMPLE_ASSOCALPHA;
        }
    }
    std::vector<std::uint8_t> row(std::size_t(TIFFScanlineSize(t)));
    if (row.size() < std::size_t(w) * samples) {
        return false;
    }
    for (std::uint32_t y = 0; y < h; ++y) {
        if (TIFFReadScanline(t, row.data(), y, 0) < 0) {
            throw FormatError("The TIFF file is damaged (" + g_tiffError + ").");
        }
        for (std::uint32_t x = 0; x < w; ++x) {
            const std::uint8_t* p = row.data() + std::size_t(x) * samples;
            core::ColorBgra c{p[2], p[1], p[0], samples == 4 ? p[3] : std::uint8_t(255)};
            if (associated && c.a != 0 && c.a != 255) {
                c.r = std::uint8_t(std::min(255, (c.r * 255 + c.a / 2) / c.a));
                c.g = std::uint8_t(std::min(255, (c.g * 255 + c.a / 2) / c.a));
                c.b = std::uint8_t(std::min(255, (c.b * 255 + c.a / 2) / c.a));
            }
            pixels[std::size_t(y) * w + x] = c;
        }
    }
    return true;
}

/// All other variants via libtiff's RGBA interface (returns premultiplied alpha).
bool readRgba(TIFF* t, std::uint32_t w, std::uint32_t h, std::vector<core::ColorBgra>& pixels) {
    std::vector<std::uint32_t> raster(std::size_t(w) * std::size_t(h));
    if (!TIFFReadRGBAImageOriented(t, w, h, raster.data(), ORIENTATION_TOPLEFT, 0)) {
        return false;
    }
    for (std::size_t i = 0; i < raster.size(); ++i) {
        const std::uint32_t p = raster[i];
        core::ColorBgra c{std::uint8_t(TIFFGetB(p)), std::uint8_t(TIFFGetG(p)), std::uint8_t(TIFFGetR(p)),
                          std::uint8_t(TIFFGetA(p))};
        if (c.a != 0 && c.a != 255) {
            c.r = std::uint8_t(std::min(255, (c.r * 255 + c.a / 2) / c.a));
            c.g = std::uint8_t(std::min(255, (c.g * 255 + c.a / 2) / c.a));
            c.b = std::uint8_t(std::min(255, (c.b * 255 + c.a / 2) / c.a));
        }
        pixels[i] = c;
    }
    return true;
}

class TiffFileType final : public FileType {
public:
    FileTypeInfo info() const override { return {"tiff", "TIFF", {"tiff", "tif"}, {"image/tiff"}, false, true}; }

    bool matchesSignature(ByteSpan head) const override {
        return head.size() >= 4 && ((head[0] == 'I' && head[1] == 'I' && (head[2] == 42 || head[2] == 43) && head[3] == 0) ||
                                    (head[0] == 'M' && head[1] == 'M' && head[2] == 0 && (head[3] == 42 || head[3] == 43)));
    }

    PropertySchema saveOptions() const override {
        PropertySchema s{saveopt::bitDepth(kDepths)};
        saveopt::addQuantizer(s, false, "bitDepth", saveopt::indexedEntries(kDepths));
        return s;
    }

    std::unique_ptr<core::Document> load(ByteSpan data) const override {
        installHandlers();
        g_tiffError.clear();
        MemoryFile file{data.data(), data.size(), nullptr, 0};
        TiffHandle h;
        h.tif = TIFFClientOpen("memory", "rm", &file, memRead, memWrite, memSeek, memClose, memSize, memMap, memUnmap);
        if (h.tif == nullptr) {
            throw FormatError("The TIFF file is damaged (" + g_tiffError + ").");
        }
        std::uint32_t w = 0;
        std::uint32_t hgt = 0;
        TIFFGetField(h.tif, TIFFTAG_IMAGEWIDTH, &w);
        TIFFGetField(h.tif, TIFFTAG_IMAGELENGTH, &hgt);
        checkImageSize(w, hgt);
        std::vector<core::ColorBgra> pixels;
        try {
            pixels.resize(std::size_t(w) * std::size_t(hgt));
        } catch (const std::bad_alloc&) {
            throw FormatError("Not enough memory for this image.");
        }
        if (!readDirect(h.tif, w, hgt, pixels) && !readRgba(h.tif, w, hgt, pixels)) {
            throw FormatError("This TIFF variant is not supported (" + g_tiffError + ").");
        }
        float xres = 0;
        float yres = 0;
        std::uint16_t unit = RESUNIT_INCH;
        TIFFGetField(h.tif, TIFFTAG_XRESOLUTION, &xres);
        TIFFGetField(h.tif, TIFFTAG_YRESOLUTION, &yres);
        TIFFGetFieldDefaulted(h.tif, TIFFTAG_RESOLUTIONUNIT, &unit);
        const double factor = unit == RESUNIT_CENTIMETER ? 2.54 : 1.0;
        // The reader already handles orientation; the EXIF sub-IFD is not read ⚠︎
        core::ImageMetadata meta;
        std::uint32_t count = 0;
        void* blob = nullptr;
        if (TIFFGetField(h.tif, TIFFTAG_ICCPROFILE, &count, &blob) && blob != nullptr && count > 0) {
            const auto* b = static_cast<const std::uint8_t*>(blob);
            meta.iccProfile.assign(b, b + count);
        }
        if (TIFFGetField(h.tif, TIFFTAG_XMLPACKET, &count, &blob) && blob != nullptr && count > 0) {
            const auto* b = static_cast<const char*>(blob);
            meta.xmp.assign(b, b + count);
        }
        return documentFromPixels({int(w), int(hgt)}, std::move(pixels), xres * factor, yres * factor,
                                  std::move(meta));
    }

    Bytes save(const core::Document& document, const PropertyValues& options) const override {
        const PropertyValues v = resolvedOptions(options);
        std::vector<core::ColorBgra> pixels = core::flatten(document);
        const core::Size size = document.size();
        int depth = saveopt::chosenDepth(v, kDepths);
        if (depth == 0) {
            depth = core::autoBitDepth(pixels.data(), pixels.size());
            if (depth == 8 && std::ranges::any_of(pixels, [](const core::ColorBgra& c) { return c.a != 255; })) {
                depth = 32; // palette without transparency
            }
        }
        if (depth != 32) {
            saveopt::flattenOnWhite(pixels);
        }
        installHandlers();
        g_tiffError.clear();
        Bytes out;
        MemoryFile file{nullptr, 0, &out, 0};
        {
            TiffHandle h;
            h.tif = TIFFClientOpen("memory", "w", &file, memRead, memWrite, memSeek, memClose, memSize, memMap,
                                   memUnmap);
            if (h.tif == nullptr) {
                throw FormatError("TIFF could not be created (" + g_tiffError + ").");
            }
            TIFF* t = h.tif;
            TIFFSetField(t, TIFFTAG_IMAGEWIDTH, std::uint32_t(size.width));
            TIFFSetField(t, TIFFTAG_IMAGELENGTH, std::uint32_t(size.height));
            TIFFSetField(t, TIFFTAG_PLANARCONFIG, PLANARCONFIG_CONTIG);
            TIFFSetField(t, TIFFTAG_ORIENTATION, ORIENTATION_TOPLEFT);
            TIFFSetField(t, TIFFTAG_COMPRESSION, COMPRESSION_LZW);
            TIFFSetField(t, TIFFTAG_XRESOLUTION, float(document.dpiX()));
            TIFFSetField(t, TIFFTAG_YRESOLUTION, float(document.dpiY()));
            TIFFSetField(t, TIFFTAG_RESOLUTIONUNIT, RESUNIT_INCH);
            TIFFSetField(t, TIFFTAG_SOFTWARE, "Zenolith");
            const core::ImageMetadata& meta = document.metadata();
            if (!meta.iccProfile.empty()) {
                TIFFSetField(t, TIFFTAG_ICCPROFILE, std::uint32_t(meta.iccProfile.size()), meta.iccProfile.data());
            }
            if (!meta.xmp.empty()) {
                TIFFSetField(t, TIFFTAG_XMLPACKET, std::uint32_t(meta.xmp.size()), meta.xmp.data());
            }
            std::vector<std::uint8_t> row;
            const std::size_t w = std::size_t(size.width);
            core::IndexedImage indexed;
            if (depth <= 8) {
                indexed = core::quantize(pixels.data(), size.width, size.height,
                                         saveopt::quantizeOptions(v, 1 << depth, false));
                TIFFSetField(t, TIFFTAG_BITSPERSAMPLE, std::uint16_t(depth));
                TIFFSetField(t, TIFFTAG_SAMPLESPERPIXEL, std::uint16_t(1));
                TIFFSetField(t, TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_PALETTE);
                const std::size_t entries = std::size_t(1) << depth;
                std::vector<std::uint16_t> r(entries, 0), g(entries, 0), b(entries, 0);
                for (std::size_t i = 0; i < indexed.palette.size() && i < entries; ++i) {
                    r[i] = std::uint16_t(indexed.palette[i].r * 257);
                    g[i] = std::uint16_t(indexed.palette[i].g * 257);
                    b[i] = std::uint16_t(indexed.palette[i].b * 257);
                }
                TIFFSetField(t, TIFFTAG_COLORMAP, r.data(), g.data(), b.data());
                row.resize(saveopt::packedRowBytes(size.width, depth));
            } else {
                const std::uint16_t channels = depth == 32 ? 4 : 3;
                TIFFSetField(t, TIFFTAG_BITSPERSAMPLE, std::uint16_t(8));
                TIFFSetField(t, TIFFTAG_SAMPLESPERPIXEL, channels);
                TIFFSetField(t, TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_RGB);
                TIFFSetField(t, TIFFTAG_PREDICTOR, PREDICTOR_HORIZONTAL);
                if (channels == 4) {
                    const std::uint16_t extra[] = {EXTRASAMPLE_UNASSALPHA};
                    TIFFSetField(t, TIFFTAG_EXTRASAMPLES, std::uint16_t(1), extra);
                }
                row.resize(w * channels);
            }
            TIFFSetField(t, TIFFTAG_ROWSPERSTRIP, TIFFDefaultStripSize(t, 0));
            for (int y = 0; y < size.height; ++y) {
                const std::size_t first = std::size_t(y) * w;
                if (depth <= 8) {
                    saveopt::packIndices(indexed.indices.data() + first, size.width, depth, row.data());
                } else {
                    const std::size_t ch = depth == 32 ? 4 : 3;
                    for (std::size_t x = 0; x < w; ++x) {
                        const core::ColorBgra& c = pixels[first + x];
                        row[x * ch] = c.r;
                        row[x * ch + 1] = c.g;
                        row[x * ch + 2] = c.b;
                        if (ch == 4) {
                            row[x * ch + 3] = c.a;
                        }
                    }
                }
                if (TIFFWriteScanline(t, row.data(), std::uint32_t(y), 0) < 0) {
                    throw FormatError("TIFF could not be created (" + g_tiffError + ").");
                }
            }
        }
        return out;
    }
};

} // namespace

std::unique_ptr<FileType> createTiffFileType() { return std::make_unique<TiffFileType>(); }

} // namespace zen::io
