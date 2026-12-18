// SPDX-License-Identifier: GPL-3.0-or-later
// WebP via libwebp. Reading: single image or first frame of an animation (like the original ⚠︎).
// Writing like the original's dialog: preset, quality, effort, lossless.
#include <zen/core/Compositor.h>
#include <zen/io/FileTypeRegistry.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <string>

#include <webp/decode.h>
#include <webp/demux.h>
#include <webp/encode.h>
#include <webp/mux.h>

namespace zen::io {

namespace {

struct Writer {
    Bytes data;
};

/// ICCP, EXIF and XMP chunks of the container.
core::ImageMetadata readMetadata(ByteSpan data) {
    core::ImageMetadata meta;
    const WebPData webp{data.data(), data.size()};
    WebPDemuxer* demux = WebPDemux(&webp);
    if (demux == nullptr) {
        return meta;
    }
    auto chunk = [&](const char* id, auto&& assign) {
        WebPChunkIterator it;
        if (WebPDemuxGetChunk(demux, id, 1, &it)) {
            assign(it.chunk.bytes, it.chunk.bytes + it.chunk.size);
            WebPDemuxReleaseChunkIterator(&it);
        }
    };
    chunk("ICCP", [&](const std::uint8_t* b, const std::uint8_t* e) { meta.iccProfile.assign(b, e); });
    chunk("EXIF", [&](const std::uint8_t* b, const std::uint8_t* e) {
        // Some programs also write the JPEG prefix "Exif\0\0"
        if (e - b > 6 && std::memcmp(b, "Exif\0\0", 6) == 0) {
            b += 6;
        }
        meta.exif.assign(b, e);
    });
    chunk("XMP ", [&](const std::uint8_t* b, const std::uint8_t* e) { meta.xmp.assign(b, e); });
    WebPDemuxDelete(demux);
    return meta;
}

/// Embeds metadata into a finished WebP stream (extended format, VP8X).
Bytes withMetadata(Bytes encoded, const core::ImageMetadata& meta) {
    if (meta.empty()) {
        return encoded;
    }
    const WebPData image{encoded.data(), encoded.size()};
    WebPMux* mux = WebPMuxCreate(&image, 0);
    if (mux == nullptr) {
        return encoded;
    }
    auto set = [&](const char* id, const std::uint8_t* d, std::size_t n) {
        if (n > 0) {
            const WebPData chunk{d, n};
            WebPMuxSetChunk(mux, id, &chunk, 1);
        }
    };
    set("ICCP", meta.iccProfile.data(), meta.iccProfile.size());
    set("EXIF", meta.exif.data(), meta.exif.size());
    set("XMP ", reinterpret_cast<const std::uint8_t*>(meta.xmp.data()), meta.xmp.size());
    WebPData assembled{};
    Bytes out;
    if (WebPMuxAssemble(mux, &assembled) == WEBP_MUX_OK) {
        out.assign(assembled.bytes, assembled.bytes + assembled.size);
        WebPDataClear(&assembled);
    } else {
        out = std::move(encoded);
    }
    WebPMuxDelete(mux);
    return out;
}

int writeBytes(const std::uint8_t* data, std::size_t size, const WebPPicture* picture) {
    auto* w = static_cast<Writer*>(picture->custom_ptr);
    try {
        w->data.insert(w->data.end(), data, data + size);
    } catch (...) {
        return 0;
    }
    return 1;
}

const char* encodeError(WebPEncodingError e) {
    switch (e) {
    case VP8_ENC_ERROR_OUT_OF_MEMORY:
    case VP8_ENC_ERROR_BITSTREAM_OUT_OF_MEMORY:
        return "not enough memory";
    case VP8_ENC_ERROR_BAD_DIMENSION:
        return "the image is larger than 16,383 × 16,383 pixels";
    default:
        return "unknown error";
    }
}

class WebpFileType final : public FileType {
public:
    FileTypeInfo info() const override { return {"webp", "WebP", {"webp"}, {"image/webp"}, false, true}; }

    bool matchesSignature(ByteSpan head) const override {
        return head.size() >= 12 && std::memcmp(head.data(), "RIFF", 4) == 0 && std::memcmp(head.data() + 8, "WEBP", 4) == 0;
    }

    PropertySchema saveOptions() const override {
        // Labels are English in the original ("Preset", "Quality", "Effort", "Lossless") ⚠︎
        return {Property::choice("preset", "Preset", {"Default", "Image", "Photo", "Drawing", "Icon", "Text"}, 2),
                Property::integer("quality", "Quality", 0, 100, 95), Property::integer("effort", "Effort", 0, 9, 7),
                Property::flag("lossless", "Lossless", false)};
    }

    std::unique_ptr<core::Document> load(ByteSpan data) const override {
        WebPBitstreamFeatures features;
        if (WebPGetFeatures(data.data(), data.size(), &features) != VP8_STATUS_OK) {
            throw FormatError("The WebP file is damaged.");
        }
        checkImageSize(features.width, features.height);
        const core::Size size{features.width, features.height};
        std::vector<core::ColorBgra> pixels(std::size_t(size.width) * std::size_t(size.height));
        if (!features.has_animation) {
            if (WebPDecodeBGRAInto(data.data(), data.size(), reinterpret_cast<std::uint8_t*>(pixels.data()),
                                   pixels.size() * 4, size.width * 4) == nullptr) {
                throw FormatError("The WebP file is damaged.");
            }
            return documentFromPixels(size, std::move(pixels), 96, 96, readMetadata(data));
        }
        WebPAnimDecoderOptions opts;
        WebPAnimDecoderOptionsInit(&opts);
        opts.color_mode = MODE_BGRA;
        opts.use_threads = 0;
        const WebPData webp{data.data(), data.size()};
        WebPAnimDecoder* dec = WebPAnimDecoderNew(&webp, &opts);
        if (dec == nullptr) {
            throw FormatError("The WebP animation is damaged.");
        }
        WebPAnimInfo animInfo;
        std::uint8_t* frame = nullptr;
        int timestamp = 0;
        const bool ok = WebPAnimDecoderGetInfo(dec, &animInfo) && WebPAnimDecoderGetNext(dec, &frame, &timestamp);
        if (ok) {
            const core::Size canvas{int(animInfo.canvas_width), int(animInfo.canvas_height)};
            pixels.resize(std::size_t(canvas.width) * std::size_t(canvas.height));
            std::memcpy(pixels.data(), frame, pixels.size() * 4);
            WebPAnimDecoderDelete(dec);
            return documentFromPixels(canvas, std::move(pixels), 96, 96, readMetadata(data));
        }
        WebPAnimDecoderDelete(dec);
        throw FormatError("The WebP animation is damaged.");
    }

    Bytes save(const core::Document& document, const PropertyValues& options) const override {
        const PropertyValues v = resolvedOptions(options);
        const std::vector<core::ColorBgra> pixels = core::flatten(document);
        const core::Size size = document.size();
        static constexpr WebPPreset kPresets[] = {WEBP_PRESET_DEFAULT, WEBP_PRESET_PICTURE, WEBP_PRESET_PHOTO,
                                                  WEBP_PRESET_DRAWING, WEBP_PRESET_ICON, WEBP_PRESET_TEXT};
        const int preset = std::clamp(v.choice("preset"), 0, 5);
        const float quality = float(std::clamp(v.integer("quality"), 0, 100));
        WebPConfig config;
        if (!WebPConfigPreset(&config, kPresets[preset], quality)) {
            throw FormatError("WebP could not be created (libwebp version mismatch).");
        }
        // Map effort 0–9 to libwebp's method 0–6 ⚠︎
        config.method = std::clamp(int(std::lround(v.integer("effort") * 6.0 / 9.0)), 0, 6);
        if (v.flag("lossless")) {
            config.lossless = 1;
            config.exact = 0;
        }
        config.thread_level = 1;
        WebPPicture picture;
        if (!WebPPictureInit(&picture)) {
            throw FormatError("WebP could not be created.");
        }
        picture.use_argb = config.lossless ? 1 : 0;
        picture.width = size.width;
        picture.height = size.height;
        Writer writer;
        picture.writer = writeBytes;
        picture.custom_ptr = &writer;
        if (!WebPPictureImportBGRA(&picture, reinterpret_cast<const std::uint8_t*>(pixels.data()), size.width * 4)) {
            WebPPictureFree(&picture);
            throw FormatError("WebP could not be created (not enough memory).");
        }
        const int ok = WebPEncode(&config, &picture);
        const WebPEncodingError error = picture.error_code;
        WebPPictureFree(&picture);
        if (!ok) {
            throw FormatError(std::string("WebP could not be created (") + encodeError(error) + ").");
        }
        return withMetadata(std::move(writer.data), document.metadata());
    }
};

} // namespace

std::unique_ptr<FileType> createWebpFileType() { return std::make_unique<WebpFileType>(); }

} // namespace zen::io
