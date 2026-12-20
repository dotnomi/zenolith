// SPDX-License-Identifier: GPL-3.0-or-later
// JPEG XR (HD Photo) via jxrlib. Reading: every pixel format jxrlib can convert to 8-bit BGRA,
// with ICC profile and XMP. Writing as in the original: quality (100 = lossless) and bit depth,
// with ICC profile and XMP. EXIF is not kept: jxrlib stores it as a loose IFD, not as the TIFF structure the
// other formats share ⚠︎.
#include <zen/core/Compositor.h>
#include <zen/io/FileTypeRegistry.h>
#include <zen/io/SaveOptions.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <string>
#include <vector>

extern "C" {
#include <JXRGlue.h>
}

// jxrlib defines these as macros, which clash with the standard library
#undef min
#undef max

namespace zen::io {

namespace {

/// Seekable output stream that grows, for the encoder (jxrlib's memory stream has a fixed size).
struct Output {
    WMPStream stream{};
    Bytes data;
    std::size_t pos = 0;
};

Output* outputOf(WMPStream* s) { return static_cast<Output*>(s->state.pvObj); }

ERR outClose(WMPStream** s) {
    *s = nullptr; // owned by Output
    return WMP_errSuccess;
}
Bool outEos(WMPStream* s) { return outputOf(s)->pos >= outputOf(s)->data.size(); }
ERR outRead(WMPStream* s, void* pv, size_t cb) {
    Output* o = outputOf(s);
    if (o->pos + cb > o->data.size()) {
        return WMP_errFileIO;
    }
    std::memcpy(pv, o->data.data() + o->pos, cb);
    o->pos += cb;
    return WMP_errSuccess;
}
ERR outWrite(WMPStream* s, const void* pv, size_t cb) {
    Output* o = outputOf(s);
    try {
        if (o->pos + cb > o->data.size()) {
            o->data.resize(o->pos + cb);
        }
    } catch (...) {
        return WMP_errOutOfMemory;
    }
    if (cb > 0) {
        std::memcpy(o->data.data() + o->pos, pv, cb);
    }
    o->pos += cb;
    return WMP_errSuccess;
}
ERR outSetPos(WMPStream* s, size_t pos) {
    outputOf(s)->pos = pos;
    return WMP_errSuccess;
}
ERR outGetPos(WMPStream* s, size_t* pos) {
    *pos = outputOf(s)->pos;
    return WMP_errSuccess;
}

class JxrFileType final : public FileType {
    static inline const std::vector<int> kDepths{32, 24};

public:
    FileTypeInfo info() const override {
        return {"jxr", "JPEG XR", {"jxr", "wdp", "wmp", "hdp"}, {"image/jxr", "image/vnd.ms-photo"}, false, true};
    }

    bool matchesSignature(ByteSpan head) const override {
        return head.size() >= 4 && head[0] == 'I' && head[1] == 'I' && head[2] == 0xBC && head[3] <= 1;
    }

    PropertySchema saveOptions() const override {
        // Recorded from the original 5.2: quality 90, bit depth (the entries are not verified ⚠︎)
        return {Property::integer("quality", "Quality", 0, 100, 90), saveopt::bitDepth(kDepths)};
    }

    std::unique_ptr<core::Document> load(ByteSpan data) const override {
        const auto damaged = [] { return FormatError("The JPEG XR file is damaged or not supported."); };
        WMPStream* stream = nullptr;
        if (Failed(CreateWS_Memory(&stream, const_cast<std::uint8_t*>(data.data()), data.size()))) {
            throw damaged();
        }
        PKImageDecode* decoder = nullptr;
        if (Failed(PKImageDecode_Create_WMP(&decoder))) {
            stream->Close(&stream);
            throw damaged();
        }
        struct Release {
            PKImageDecode*& d;
            PKFormatConverter*& c;
            ~Release() {
                if (c != nullptr) {
                    c->Release(&c);
                }
                if (d != nullptr) {
                    d->Release(&d);
                }
            }
        };
        PKFormatConverter* converter = nullptr;
        const Release release{decoder, converter};
        if (Failed(decoder->Initialize(decoder, stream))) {
            stream->Close(&stream);
            throw damaged();
        }
        decoder->fStreamOwner = TRUE; // from here Release closes the stream
        // Decode the alpha plane too (jxrlib leaves it out unless asked)
        decoder->WMP.wmiSCP.uAlphaMode = decoder->WMP.bHasAlpha ? 2 : 0;
        I32 width = 0;
        I32 height = 0;
        decoder->GetSize(decoder, &width, &height);
        checkImageSize(width, height);
        Float dpiX = 96;
        Float dpiY = 96;
        decoder->GetResolution(decoder, &dpiX, &dpiY);

        // Convert to BGRA if jxrlib can, else to BGR (formats without alpha)
        PKPixelFormatGUID target = GUID_PKPixelFormat32bppBGRA;
        int channels = 4;
        if (Failed(PKCodecFactory_CreateFormatConverter(&converter))) {
            throw damaged();
        }
        if (Failed(converter->Initialize(converter, decoder, nullptr, target))) {
            converter->Release(&converter);
            PKCodecFactory_CreateFormatConverter(&converter);
            target = GUID_PKPixelFormat24bppBGR;
            channels = 3;
            if (converter == nullptr || Failed(converter->Initialize(converter, decoder, nullptr, target))) {
                throw FormatError("This kind of JPEG XR image is not supported.");
            }
        }
        // jxrlib writes whole macroblocks: leave room for 16 extra rows and columns
        const int paddedWidth = (width + 15) / 16 * 16;
        const std::size_t stride = std::size_t(paddedWidth) * std::size_t(channels);
        std::vector<std::uint8_t> buffer(stride * std::size_t((height + 15) / 16 * 16));
        const PKRect rect{0, 0, width, height};
        if (Failed(converter->Copy(converter, &rect, buffer.data(), U32(stride)))) {
            throw damaged();
        }
        std::vector<core::ColorBgra> pixels(std::size_t(width) * std::size_t(height));
        for (int y = 0; y < height; ++y) {
            const std::uint8_t* src = buffer.data() + std::size_t(y) * stride;
            core::ColorBgra* dst = pixels.data() + std::size_t(y) * std::size_t(width);
            for (int x = 0; x < width; ++x, src += channels) {
                dst[x] = core::ColorBgra::fromRgba(src[2], src[1], src[0], channels == 4 ? src[3] : 255);
            }
        }

        core::ImageMetadata meta;
        U32 size = 0;
        if (!Failed(decoder->GetColorContext(decoder, nullptr, &size)) && size > 0) {
            meta.iccProfile.resize(size);
            if (Failed(decoder->GetColorContext(decoder, meta.iccProfile.data(), &size))) {
                meta.iccProfile.clear();
            }
        }
#ifdef ZEN_JXR_READS_XMP
        size = 0;
        if (!Failed(PKImageDecode_GetXMPMetadata_WMP(decoder, nullptr, &size)) && size > 0) {
            std::vector<std::uint8_t> xmp(size);
            if (!Failed(PKImageDecode_GetXMPMetadata_WMP(decoder, xmp.data(), &size))) {
                meta.xmp.assign(xmp.begin(), xmp.begin() + std::min<std::size_t>(size, xmp.size()));
                while (!meta.xmp.empty() && meta.xmp.back() == '\0') {
                    meta.xmp.pop_back();
                }
            }
        }
#endif
        return documentFromPixels({width, height}, std::move(pixels), dpiX > 0 ? dpiX : 96, dpiY > 0 ? dpiY : 96,
                                  std::move(meta));
    }

    Bytes save(const core::Document& document, const PropertyValues& options) const override {
        const PropertyValues v = resolvedOptions(options);
        const auto failed = [] { return FormatError("JPEG XR could not be created."); };
        const core::Size size = document.size();
        std::vector<core::ColorBgra> pixels = core::flatten(document);
        const bool hasAlpha = std::any_of(pixels.begin(), pixels.end(), [](core::ColorBgra c) { return c.a != 255; });
        int depth = saveopt::chosenDepth(v, kDepths);
        if (depth == 0) {
            depth = hasAlpha ? 32 : 24;
        }
        const bool alpha = depth == 32;
        if (!alpha && hasAlpha) {
            saveopt::flattenOnWhite(pixels);
        }
        // Quantizer 1 is lossless; quality 100–0 maps to 1–81 ⚠︎
        const int quality = std::clamp(v.integer("quality"), 0, 100);
        const bool lossless = quality == 100;
        const U8 qp = U8(1 + std::lround((100 - quality) * 0.8));

        CWMIStrCodecParam params{};
        params.bVerbose = FALSE;
        params.cfColorFormat = YUV_444;
        params.bdBitDepth = BD_LONG;
        params.bfBitstreamFormat = FREQUENCY;
        params.bProgressiveMode = TRUE;
        params.olOverlap = lossless ? OL_NONE : OL_ONE;
        params.sbSubband = SB_ALL;
        params.uAlphaMode = alpha ? 2 : 0;
        params.uiDefaultQPIndex = qp;
        params.uiDefaultQPIndexAlpha = qp;

        Output output;
        output.stream.state.pvObj = &output;
        output.stream.fMem = FALSE;
        output.stream.Close = outClose;
        output.stream.EOS = outEos;
        output.stream.Read = outRead;
        output.stream.Write = outWrite;
        output.stream.SetPos = outSetPos;
        output.stream.GetPos = outGetPos;

        PKImageEncode* encoder = nullptr;
        if (Failed(PKImageEncode_Create_WMP(&encoder))) {
            throw failed();
        }
        struct Release {
            PKImageEncode*& e;
            ~Release() {
                if (e != nullptr) {
                    e->Release(&e);
                }
            }
        } release{encoder};
        if (Failed(encoder->Initialize(encoder, &output.stream, &params, sizeof params))) {
            throw failed();
        }
        encoder->WMP.wmiSCP_Alpha.uiDefaultQPIndex = qp;
        if (Failed(encoder->SetPixelFormat(encoder, alpha ? GUID_PKPixelFormat32bppBGRA : GUID_PKPixelFormat24bppBGR)) ||
            Failed(encoder->SetSize(encoder, size.width, size.height)) ||
            Failed(encoder->SetResolution(encoder, Float(document.dpiX()), Float(document.dpiY())))) {
            throw failed();
        }
        const core::ImageMetadata& meta = document.metadata();
        if (!meta.iccProfile.empty()) {
            encoder->SetColorContext(encoder, meta.iccProfile.data(), U32(meta.iccProfile.size()));
        }
        if (!meta.xmp.empty()) {
            PKImageEncode_SetXMPMetadata_WMP(encoder, reinterpret_cast<const U8*>(meta.xmp.data()), U32(meta.xmp.size()));
        }

        const int channels = alpha ? 4 : 3;
        const std::size_t stride = std::size_t(size.width) * std::size_t(channels);
        std::vector<std::uint8_t> rows(stride * std::size_t(size.height));
        std::uint8_t* out = rows.data();
        for (const core::ColorBgra c : pixels) {
            *out++ = c.b;
            *out++ = c.g;
            *out++ = c.r;
            if (alpha) {
                *out++ = c.a;
            }
        }
        pixels = {};
        if (Failed(encoder->WritePixels(encoder, U32(size.height), rows.data(), U32(stride)))) {
            throw failed();
        }
        encoder->Release(&encoder); // writes the remaining header fields
        return std::move(output.data);
    }
};

} // namespace

std::unique_ptr<FileType> createJxrFileType() { return std::make_unique<JxrFileType>(); }

} // namespace zen::io
