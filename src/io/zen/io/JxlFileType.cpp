// SPDX-License-Identifier: GPL-3.0-or-later
// JPEG XL via libjxl. Reading: the image (turned as the file says) with the ICC profile of the
// decoded pixels, EXIF and XMP boxes. Writing: quality, effort, lossless, with the metadata.
// Builds with libjxl 0.7 (Ubuntu 24.04) and newer versions.
#include <zen/core/Compositor.h>
#include <zen/io/FileTypeRegistry.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <memory>
#include <string>

#include <jxl/decode.h>
#include <jxl/encode.h>
#include <jxl/thread_parallel_runner.h>
#include <jxl/version.h>

namespace zen::io {

namespace {

#if JPEGXL_NUMERIC_VERSION >= JPEGXL_COMPUTE_NUMERIC_VERSION(0, 9, 0)
#define ZEN_JXL_ICC_ARGS(target) (target)
#else
#define ZEN_JXL_ICC_ARGS(target) nullptr, (target)
#endif

struct Runner {
    Runner() : runner(JxlThreadParallelRunnerCreate(nullptr, JxlThreadParallelRunnerDefaultNumWorkerThreads())) {}
    ~Runner() { JxlThreadParallelRunnerDestroy(runner); }
    Runner(const Runner&) = delete;
    Runner& operator=(const Runner&) = delete;
    void* runner;
};

struct DecoderDeleter {
    void operator()(JxlDecoder* d) const { JxlDecoderDestroy(d); }
};
struct EncoderDeleter {
    void operator()(JxlEncoder* e) const { JxlEncoderDestroy(e); }
};

/// Butteraugli distance for a quality of 0–100, as the reference encoder (cjxl) maps it.
float distanceForQuality(int quality) {
    if (quality >= 100) {
        return 0.0f;
    }
    if (quality >= 30) {
        return 0.1f + float(100 - quality) * 0.09f;
    }
    const float q = float(quality);
    return 53.0f / 3000.0f * q * q - 23.0f / 20.0f * q + 25.0f;
}

class JxlFileType final : public FileType {
public:
    FileTypeInfo info() const override { return {"jxl", "JPEG XL", {"jxl"}, {"image/jxl"}, false, true}; }

    bool matchesSignature(ByteSpan head) const override {
        static constexpr std::uint8_t kCodestream[] = {0xFF, 0x0A};
        static constexpr std::uint8_t kContainer[] = {0, 0, 0, 0x0C, 'J', 'X', 'L', ' ', 0x0D, 0x0A, 0x87, 0x0A};
        return (head.size() >= 2 && std::memcmp(head.data(), kCodestream, 2) == 0) ||
               (head.size() >= 12 && std::memcmp(head.data(), kContainer, 12) == 0);
    }

    PropertySchema saveOptions() const override {
        // Recorded from the original 5.2: quality 90, lossless, effort 7
        return {Property::integer("quality", "Quality", 0, 100, 90), Property::flag("lossless", "Lossless", false),
                Property::integer("effort", "Effort", 1, 9, 7)};
    }

    std::unique_ptr<core::Document> load(ByteSpan data) const override {
        const std::unique_ptr<JxlDecoder, DecoderDeleter> dec(JxlDecoderCreate(nullptr));
        Runner runner;
        const auto damaged = [] { return FormatError("The JPEG XL file is damaged or not supported."); };
        if (!dec || JxlDecoderSubscribeEvents(dec.get(), JXL_DEC_BASIC_INFO | JXL_DEC_COLOR_ENCODING |
                                                             JXL_DEC_FULL_IMAGE | JXL_DEC_BOX) != JXL_DEC_SUCCESS) {
            throw damaged();
        }
        JxlDecoderSetParallelRunner(dec.get(), JxlThreadParallelRunner, runner.runner);
        JxlDecoderSetDecompressBoxes(dec.get(), JXL_TRUE);
        JxlDecoderSetInput(dec.get(), data.data(), data.size());
        JxlDecoderCloseInput(dec.get());

        const JxlPixelFormat format{4, JXL_TYPE_UINT8, JXL_NATIVE_ENDIAN, 0};
        JxlBasicInfo info{};
        std::vector<std::uint8_t> rgba;
        core::ImageMetadata meta;
        std::vector<std::uint8_t> box;      // box being read (Exif or xml)
        std::string boxType;
        bool imageDone = false;
        const auto finishBox = [&] {
            if (boxType.empty()) {
                return;
            }
            box.resize(box.size() - JxlDecoderReleaseBoxBuffer(dec.get()));
            if (boxType == "Exif" && box.size() > 4 && meta.exif.empty()) {
                // 4-byte offset to the TIFF header, as in HEIF
                const std::size_t offset = (std::size_t(box[0]) << 24) | (std::size_t(box[1]) << 16) |
                                           (std::size_t(box[2]) << 8) | std::size_t(box[3]);
                if (4 + offset < box.size()) {
                    meta.exif.assign(box.begin() + std::ptrdiff_t(4 + offset), box.end());
                }
            } else if (boxType == "xml " && meta.xmp.empty()) {
                meta.xmp.assign(box.begin(), box.end());
            }
            boxType.clear();
        };

        for (;;) {
            const JxlDecoderStatus status = JxlDecoderProcessInput(dec.get());
            if (status == JXL_DEC_ERROR || status == JXL_DEC_NEED_MORE_INPUT) {
                if (imageDone) {
                    break; // a damaged box after the image: keep the image
                }
                throw damaged();
            }
            if (status == JXL_DEC_SUCCESS) {
                finishBox();
                break;
            }
            if (status == JXL_DEC_BASIC_INFO) {
                if (JxlDecoderGetBasicInfo(dec.get(), &info) != JXL_DEC_SUCCESS) {
                    throw damaged();
                }
                checkImageSize(info.xsize, info.ysize);
            } else if (status == JXL_DEC_COLOR_ENCODING) {
                // Lossy images (XYB) have no color space of their own: ask for sRGB, not linear sRGB
                if (!info.uses_original_profile) {
                    JxlColorEncoding srgb;
                    JxlColorEncodingSetToSRGB(&srgb, info.num_color_channels == 1 ? JXL_TRUE : JXL_FALSE);
                    JxlDecoderSetPreferredColorProfile(dec.get(), &srgb);
                }
                // Plain sRGB stays without a profile, as in the other formats
                JxlColorEncoding encoded;
                if (JxlDecoderGetColorAsEncodedProfile(dec.get(), ZEN_JXL_ICC_ARGS(JXL_COLOR_PROFILE_TARGET_DATA),
                                                       &encoded) == JXL_DEC_SUCCESS &&
                    encoded.color_space != JXL_COLOR_SPACE_UNKNOWN && encoded.color_space != JXL_COLOR_SPACE_XYB &&
                    encoded.white_point == JXL_WHITE_POINT_D65 && encoded.primaries == JXL_PRIMARIES_SRGB &&
                    encoded.transfer_function == JXL_TRANSFER_FUNCTION_SRGB) {
                    continue;
                }
                std::size_t size = 0;
                if (JxlDecoderGetICCProfileSize(dec.get(), ZEN_JXL_ICC_ARGS(JXL_COLOR_PROFILE_TARGET_DATA), &size) ==
                        JXL_DEC_SUCCESS &&
                    size > 0) {
                    meta.iccProfile.resize(size);
                    if (JxlDecoderGetColorAsICCProfile(dec.get(), ZEN_JXL_ICC_ARGS(JXL_COLOR_PROFILE_TARGET_DATA),
                                                       meta.iccProfile.data(), size) != JXL_DEC_SUCCESS) {
                        meta.iccProfile.clear();
                    }
                }
            } else if (status == JXL_DEC_NEED_IMAGE_OUT_BUFFER) {
                std::size_t size = 0;
                if (JxlDecoderImageOutBufferSize(dec.get(), &format, &size) != JXL_DEC_SUCCESS) {
                    throw damaged();
                }
                rgba.resize(size);
                if (JxlDecoderSetImageOutBuffer(dec.get(), &format, rgba.data(), rgba.size()) != JXL_DEC_SUCCESS) {
                    throw damaged();
                }
            } else if (status == JXL_DEC_FULL_IMAGE) {
                imageDone = true;
            } else if (status == JXL_DEC_BOX) {
                finishBox();
                JxlBoxType type;
                if (JxlDecoderGetBoxType(dec.get(), type, JXL_TRUE) == JXL_DEC_SUCCESS &&
                    (std::memcmp(type, "Exif", 4) == 0 || std::memcmp(type, "xml ", 4) == 0)) {
                    boxType.assign(type, 4);
                    box.assign(64 * 1024, 0);
                    JxlDecoderSetBoxBuffer(dec.get(), box.data(), box.size());
                }
            } else if (status == JXL_DEC_BOX_NEED_MORE_OUTPUT) {
                const std::size_t used = box.size() - JxlDecoderReleaseBoxBuffer(dec.get());
                if (box.size() >= (16u << 20)) {
                    throw FormatError("The metadata of the JPEG XL file is too large.");
                }
                box.resize(box.size() * 2);
                JxlDecoderSetBoxBuffer(dec.get(), box.data() + used, box.size() - used);
            }
        }
        if (!imageDone || rgba.size() < std::size_t(info.xsize) * info.ysize * 4) {
            throw damaged();
        }
        const int width = int(info.xsize);
        const int height = int(info.ysize);
        std::vector<core::ColorBgra> pixels(std::size_t(width) * std::size_t(height));
        for (std::size_t i = 0; i < pixels.size(); ++i) {
            const std::uint8_t* p = rgba.data() + i * 4;
            pixels[i] = core::ColorBgra::fromRgba(p[0], p[1], p[2], p[3]);
        }
        // The decoder has already turned the image: the EXIF orientation must not do it again.
        core::resetExifOrientation(meta.exif);
        return documentFromPixels({width, height}, std::move(pixels), 96, 96, std::move(meta));
    }

    Bytes save(const core::Document& document, const PropertyValues& options) const override {
        const PropertyValues v = resolvedOptions(options);
        const std::unique_ptr<JxlEncoder, EncoderDeleter> enc(JxlEncoderCreate(nullptr));
        Runner runner;
        const auto failed = [] { return FormatError("JPEG XL could not be created."); };
        if (!enc) {
            throw failed();
        }
        JxlEncoderSetParallelRunner(enc.get(), JxlThreadParallelRunner, runner.runner);
        const core::ImageMetadata& meta = document.metadata();
        const bool lossless = v.flag("lossless");
        const bool boxes = !meta.exif.empty() || !meta.xmp.empty();
        if (boxes) {
            JxlEncoderUseContainer(enc.get(), JXL_TRUE);
            JxlEncoderUseBoxes(enc.get());
        }

        const core::Size size = document.size();
        const std::vector<core::ColorBgra> pixels = core::flatten(document);
        const bool alpha = std::any_of(pixels.begin(), pixels.end(), [](core::ColorBgra c) { return c.a != 255; });
        JxlBasicInfo info;
        JxlEncoderInitBasicInfo(&info);
        info.xsize = std::uint32_t(size.width);
        info.ysize = std::uint32_t(size.height);
        info.bits_per_sample = 8;
        info.num_color_channels = 3;
        info.num_extra_channels = alpha ? 1 : 0;
        info.alpha_bits = alpha ? 8 : 0;
        // With an ICC profile the pixels stay in its color space (no XYB): the profile must keep fitting them.
        info.uses_original_profile = lossless || !meta.iccProfile.empty() ? JXL_TRUE : JXL_FALSE;
        if (JxlEncoderSetBasicInfo(enc.get(), &info) != JXL_ENC_SUCCESS) {
            throw failed();
        }
        if (alpha) {
            JxlExtraChannelInfo channel;
            JxlEncoderInitExtraChannelInfo(JXL_CHANNEL_ALPHA, &channel);
            channel.bits_per_sample = 8;
            JxlEncoderSetExtraChannelInfo(enc.get(), 0, &channel);
        }
        bool colorSet = false;
        if (!meta.iccProfile.empty()) {
            colorSet = JxlEncoderSetICCProfile(enc.get(), meta.iccProfile.data(), meta.iccProfile.size()) == JXL_ENC_SUCCESS;
        }
        if (!colorSet) {
            JxlColorEncoding srgb;
            JxlColorEncodingSetToSRGB(&srgb, JXL_FALSE);
            JxlEncoderSetColorEncoding(enc.get(), &srgb);
        }

        JxlEncoderFrameSettings* settings = JxlEncoderFrameSettingsCreate(enc.get(), nullptr);
        JxlEncoderFrameSettingsSetOption(settings, JXL_ENC_FRAME_SETTING_EFFORT, std::clamp(v.integer("effort"), 1, 9));
        if (lossless) {
            JxlEncoderSetFrameLossless(settings, JXL_TRUE);
        } else {
            JxlEncoderSetFrameDistance(settings, distanceForQuality(std::clamp(v.integer("quality"), 0, 100)));
        }

        if (boxes) {
            if (!meta.exif.empty()) {
                std::vector<std::uint8_t> exif(4, 0); // offset 0: the TIFF header follows directly
                exif.insert(exif.end(), meta.exif.begin(), meta.exif.end());
                JxlEncoderAddBox(enc.get(), "Exif", exif.data(), exif.size(), JXL_FALSE);
            }
            if (!meta.xmp.empty()) {
                JxlEncoderAddBox(enc.get(), "xml ", reinterpret_cast<const std::uint8_t*>(meta.xmp.data()),
                                 meta.xmp.size(), JXL_FALSE);
            }
            JxlEncoderCloseBoxes(enc.get());
        }

        std::vector<std::uint8_t> rgba(pixels.size() * (alpha ? 4 : 3));
        std::uint8_t* out = rgba.data();
        for (const core::ColorBgra c : pixels) {
            *out++ = c.r;
            *out++ = c.g;
            *out++ = c.b;
            if (alpha) {
                *out++ = c.a;
            }
        }
        const JxlPixelFormat format{alpha ? 4u : 3u, JXL_TYPE_UINT8, JXL_NATIVE_ENDIAN, 0};
        if (JxlEncoderAddImageFrame(settings, &format, rgba.data(), rgba.size()) != JXL_ENC_SUCCESS) {
            throw failed();
        }
        JxlEncoderCloseInput(enc.get());

        Bytes result(64 * 1024);
        std::uint8_t* next = result.data();
        std::size_t avail = result.size();
        for (;;) {
            const JxlEncoderStatus status = JxlEncoderProcessOutput(enc.get(), &next, &avail);
            if (status == JXL_ENC_SUCCESS) {
                break;
            }
            if (status != JXL_ENC_NEED_MORE_OUTPUT) {
                throw failed();
            }
            const std::size_t used = std::size_t(next - result.data());
            result.resize(result.size() * 2);
            next = result.data() + used;
            avail = result.size() - used;
        }
        result.resize(std::size_t(next - result.data()));
        return result;
    }
};

} // namespace

std::unique_ptr<FileType> createJxlFileType() { return std::make_unique<JxlFileType>(); }

} // namespace zen::io
