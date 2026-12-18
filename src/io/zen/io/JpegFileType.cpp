// SPDX-License-Identifier: GPL-3.0-or-later
// JPEG via libjpeg(-turbo).
//
// libjpeg reports errors via longjmp. So that no C++ destructor is skipped, all C++ objects
// live outside the functions that call setjmp (decode/encode receive them by reference or
// on the heap).
#include <zen/core/Compositor.h>
#include <zen/io/FileTypeRegistry.h>
#include <zen/io/SaveOptions.h>

#include <algorithm>
#include <cmath>
#include <csetjmp>
#include <cstring>
#include <cstdio>
#include <cstdlib>
#include <new>

#include <jpeglib.h>

#if !defined(JCS_EXTENSIONS)
#error "libjpeg-turbo with JCS_EXTENSIONS is required"
#endif

namespace zen::io {

namespace {

struct JpegError {
    jpeg_error_mgr pub;
    std::jmp_buf jump;
    char message[JMSG_LENGTH_MAX];
};

void onError(j_common_ptr cinfo) {
    auto* err = reinterpret_cast<JpegError*>(cinfo->err);
    (*cinfo->err->format_message)(cinfo, err->message);
    std::longjmp(err->jump, 1);
}

void onOutputMessage(j_common_ptr /*cinfo*/) {} // do not print warnings to stderr

struct Decoded {
    int width = 0;
    int height = 0;
    double dpiX = 0;
    double dpiY = 0;
    std::vector<core::ColorBgra> pixels;
    std::vector<std::uint8_t> scratch;
    core::ImageMetadata metadata;
};

constexpr char kExifId[] = "Exif\0";             // + another \0 from the literal
constexpr char kXmpId[] = "http://ns.adobe.com/xap/1.0/"; // + \0 from the literal

bool decode(ByteSpan data, Decoded& out, std::string& error) {
    jpeg_decompress_struct cinfo;
    JpegError jerr;
    cinfo.err = jpeg_std_error(&jerr.pub);
    jerr.pub.error_exit = onError;
    jerr.pub.output_message = onOutputMessage;
    if (setjmp(jerr.jump)) {
        jpeg_destroy_decompress(&cinfo);
        error.assign(jerr.message);
        return false;
    }
    jpeg_create_decompress(&cinfo);
    jpeg_mem_src(&cinfo, data.data(), static_cast<unsigned long>(data.size()));
    jpeg_save_markers(&cinfo, JPEG_APP0 + 1, 0xFFFF);
    jpeg_save_markers(&cinfo, JPEG_APP0 + 2, 0xFFFF);
    jpeg_read_header(&cinfo, TRUE);

    if (cinfo.image_width == 0 || cinfo.image_height == 0 || cinfo.image_width > core::kMaxImageDimension ||
        cinfo.image_height > core::kMaxImageDimension) {
        jpeg_destroy_decompress(&cinfo);
        error.assign("invalid image dimensions");
        return false;
    }
    const bool cmyk = cinfo.jpeg_color_space == JCS_CMYK || cinfo.jpeg_color_space == JCS_YCCK;
    const bool inverted = cinfo.saw_Adobe_marker;
    cinfo.out_color_space = cmyk ? JCS_CMYK : JCS_EXT_BGRA;
    jpeg_start_decompress(&cinfo);

    const int w = static_cast<int>(cinfo.output_width);
    const int h = static_cast<int>(cinfo.output_height);
    try {
        out.pixels.resize(static_cast<std::size_t>(w) * static_cast<std::size_t>(h));
        out.scratch.resize(cmyk ? static_cast<std::size_t>(w) * 4 : 0);
    } catch (const std::bad_alloc&) {
        jpeg_destroy_decompress(&cinfo);
        error.assign("not enough memory");
        return false;
    }
    while (cinfo.output_scanline < cinfo.output_height) {
        const int y = static_cast<int>(cinfo.output_scanline);
        core::ColorBgra* dst = out.pixels.data() + static_cast<std::ptrdiff_t>(y) * w;
        JSAMPROW row = cmyk ? out.scratch.data() : reinterpret_cast<JSAMPROW>(dst);
        jpeg_read_scanlines(&cinfo, &row, 1);
        if (cmyk) {
            for (int x = 0; x < w; ++x) {
                int c = row[x * 4], m = row[x * 4 + 1], ye = row[x * 4 + 2], k = row[x * 4 + 3];
                if (!inverted) {
                    c = 255 - c;
                    m = 255 - m;
                    ye = 255 - ye;
                    k = 255 - k;
                }
                dst[x] = core::ColorBgra::fromRgba(static_cast<std::uint8_t>(c * k / 255),
                                                   static_cast<std::uint8_t>(m * k / 255),
                                                   static_cast<std::uint8_t>(ye * k / 255));
            }
        }
    }
    if (cinfo.saw_JFIF_marker && cinfo.X_density > 0 && cinfo.Y_density > 0) {
        const double factor = cinfo.density_unit == 1 ? 1.0 : (cinfo.density_unit == 2 ? 2.54 : 0.0);
        out.dpiX = cinfo.X_density * factor;
        out.dpiY = cinfo.Y_density * factor;
    }
    for (jpeg_saved_marker_ptr m = cinfo.marker_list; m != nullptr; m = m->next) {
        if (m->marker != JPEG_APP0 + 1) {
            continue;
        }
        if (m->data_length > sizeof kExifId && std::memcmp(m->data, kExifId, sizeof kExifId) == 0 &&
            out.metadata.exif.empty()) {
            out.metadata.exif.assign(m->data + sizeof kExifId, m->data + m->data_length);
        } else if (m->data_length > sizeof kXmpId && std::memcmp(m->data, kXmpId, sizeof kXmpId) == 0 &&
                   out.metadata.xmp.empty()) {
            out.metadata.xmp.assign(reinterpret_cast<const char*>(m->data) + sizeof kXmpId,
                                    reinterpret_cast<const char*>(m->data) + m->data_length);
        }
    }
    JOCTET* icc = nullptr;
    unsigned int iccLength = 0;
    if (!cmyk && jpeg_read_icc_profile(&cinfo, &icc, &iccLength)) {
        out.metadata.iccProfile.assign(icc, icc + iccLength);
        std::free(icc);
    }
    out.width = w;
    out.height = h;
    jpeg_finish_decompress(&cinfo);
    jpeg_destroy_decompress(&cinfo);
    return true;
}

struct MemoryDest {
    unsigned char* buffer = nullptr;
    unsigned long size = 0;
    ~MemoryDest() { std::free(buffer); }
};

/// subsampling: 0 = 4:4:4, 1 = 4:2:2, 2 = 4:4:0, 3 = 4:2:0 (order as in the original)
bool encode(const std::vector<core::ColorBgra>& pixels, int w, int h, int quality, int subsampling, double dpiX,
            double dpiY, const core::ImageMetadata& meta, const std::vector<std::uint8_t>& exifMarker,
            const std::vector<std::uint8_t>& xmpMarker, MemoryDest& dest, std::string& error) {
    jpeg_compress_struct cinfo;
    JpegError jerr;
    cinfo.err = jpeg_std_error(&jerr.pub);
    jerr.pub.error_exit = onError;
    jerr.pub.output_message = onOutputMessage;
    if (setjmp(jerr.jump)) {
        jpeg_destroy_compress(&cinfo);
        error.assign(jerr.message);
        return false;
    }
    jpeg_create_compress(&cinfo);
    jpeg_mem_dest(&cinfo, &dest.buffer, &dest.size);
    cinfo.image_width = static_cast<JDIMENSION>(w);
    cinfo.image_height = static_cast<JDIMENSION>(h);
    cinfo.input_components = 4;
    cinfo.in_color_space = JCS_EXT_BGRA;
    jpeg_set_defaults(&cinfo);
    jpeg_set_quality(&cinfo, quality, TRUE);
    static constexpr int kH[4] = {1, 2, 1, 2};
    static constexpr int kV[4] = {1, 1, 2, 2};
    const int mode = subsampling < 0 || subsampling > 3 ? 1 : subsampling;
    cinfo.comp_info[0].h_samp_factor = kH[mode];
    cinfo.comp_info[0].v_samp_factor = kV[mode];
    cinfo.comp_info[1].h_samp_factor = cinfo.comp_info[1].v_samp_factor = 1;
    cinfo.comp_info[2].h_samp_factor = cinfo.comp_info[2].v_samp_factor = 1;
    cinfo.write_JFIF_header = TRUE;
    cinfo.density_unit = 1;
    cinfo.X_density = static_cast<UINT16>(std::clamp<long>(std::lround(dpiX), 1, 65535));
    cinfo.Y_density = static_cast<UINT16>(std::clamp<long>(std::lround(dpiY), 1, 65535));
    jpeg_start_compress(&cinfo, TRUE);
    if (!exifMarker.empty()) {
        jpeg_write_marker(&cinfo, JPEG_APP0 + 1, exifMarker.data(), unsigned(exifMarker.size()));
    }
    if (!meta.iccProfile.empty()) {
        jpeg_write_icc_profile(&cinfo, meta.iccProfile.data(), unsigned(meta.iccProfile.size()));
    }
    if (!xmpMarker.empty()) {
        jpeg_write_marker(&cinfo, JPEG_APP0 + 1, xmpMarker.data(), unsigned(xmpMarker.size()));
    }
    while (cinfo.next_scanline < cinfo.image_height) {
        const auto* src = pixels.data() + static_cast<std::ptrdiff_t>(cinfo.next_scanline) * w;
        JSAMPROW row = const_cast<JSAMPROW>(reinterpret_cast<const JSAMPLE*>(src));
        jpeg_write_scanlines(&cinfo, &row, 1);
    }
    jpeg_finish_compress(&cinfo);
    jpeg_destroy_compress(&cinfo);
    return true;
}

class JpegFileType final : public FileType {
public:
    FileTypeInfo info() const override {
        return {"jpeg", "JPEG", {"jpg", "jpeg", "jpe", "jfif"}, {"image/jpeg"}, false, true};
    }

    bool matchesSignature(ByteSpan head) const override {
        return head.size() >= 3 && head[0] == 0xFF && head[1] == 0xD8 && head[2] == 0xFF;
    }

    PropertySchema saveOptions() const override {
        // Recorded from the original 5.2: quality 95, chroma subsampling 4:2:2
        return {Property::integer("quality", "Quality", 1, 100, 95),
                Property::choice("subsampling", "Chroma subsampling",
                                 {"4:4:4 (best quality)", "4:2:2", "4:4:0", "4:2:0 (best compression)"}, 1)};
    }

    std::unique_ptr<core::Document> load(ByteSpan data) const override {
        Decoded decoded;
        std::string error;
        if (!decode(data, decoded, error)) {
            throw FormatError("The JPEG file is damaged or not supported (" + error + ").");
        }
        return documentFromPixels({decoded.width, decoded.height}, std::move(decoded.pixels), decoded.dpiX,
                                  decoded.dpiY, std::move(decoded.metadata));
    }

    Bytes save(const core::Document& document, const PropertyValues& options) const override {
        const PropertyValues v = resolvedOptions(options);
        std::vector<core::ColorBgra> pixels = core::flatten(document);
        // JPEG has no transparency: composite onto white.
        saveopt::flattenOnWhite(pixels);
        const int quality = std::clamp(v.integer("quality"), 1, 100);
        // APP1 segments are limited to 65,533 bytes; larger blocks are dropped ⚠︎
        const core::ImageMetadata& meta = document.metadata();
        std::vector<std::uint8_t> exifMarker;
        if (!meta.exif.empty() && meta.exif.size() + sizeof kExifId <= 65533) {
            exifMarker.assign(kExifId, kExifId + sizeof kExifId);
            exifMarker.insert(exifMarker.end(), meta.exif.begin(), meta.exif.end());
        }
        std::vector<std::uint8_t> xmpMarker;
        if (!meta.xmp.empty() && meta.xmp.size() + sizeof kXmpId <= 65533) {
            xmpMarker.assign(kXmpId, kXmpId + sizeof kXmpId);
            xmpMarker.insert(xmpMarker.end(), meta.xmp.begin(), meta.xmp.end());
        }
        auto dest = std::make_unique<MemoryDest>();
        std::string error;
        if (!encode(pixels, document.size().width, document.size().height, quality, v.choice("subsampling"),
                    document.dpiX(), document.dpiY(), meta, exifMarker, xmpMarker, *dest, error)) {
            throw FormatError("JPEG could not be created (" + error + ").");
        }
        return Bytes(dest->buffer, dest->buffer + dest->size);
    }
};

} // namespace

std::unique_ptr<FileType> createJpegFileType() { return std::make_unique<JpegFileType>(); }

} // namespace zen::io
