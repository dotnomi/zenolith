// SPDX-License-Identifier: GPL-3.0-or-later
// HEIC and AVIF via libheif (HEVC and AV1 in the same HEIF container). Reading: the primary image,
// turned as the file says (irot/imir), with ICC profile, EXIF and XMP. Writing with the options of
// the original's dialogs (HEIC: quality; AVIF: quality, lossless, alpha, preset, subsampling) and
// the metadata of the image.
// Saving needs an encoder plugin of libheif (x265 for HEIC, aom for AVIF); without it the format
// can only be opened.
// The AppImage and the portable build bring only the AV1 plugins: HEVC is patented, so they use
// the HEVC plugins of the system when they are installed.
#include <zen/core/Compositor.h>
#include <zen/io/FileTypeRegistry.h>

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <memory>
#include <string>

#include <dlfcn.h>
#include <libheif/heif.h>

namespace zen::io {

namespace {

/// HEVC plugins of libheif that the bundled builds take from the system (Debian/Ubuntu, Fedora
/// with RPM Fusion, and plugin builds on other distributions).
constexpr const char* kSystemPluginDirs[] = {
    "/usr/lib/x86_64-linux-gnu/libheif/plugins", "/usr/lib/aarch64-linux-gnu/libheif/plugins",
    "/usr/lib64/libheif/plugins", "/usr/lib/libheif/plugins"};
constexpr const char* kHevcPlugins[] = {"libheif-libde265.so", "libheif-ffmpegdec.so", "libheif-x265.so",
                                        "libheif-kvazaar.so"};

/// libheif loads its codec plugins in heif_init(); once for the whole program.
/// The AppImage and the portable build bring their own plugins in lib/heif-plugins next to bin/,
/// without HEVC; installed HEVC plugins of the system are added. A plugin that does not fit the
/// bundled libheif is skipped: libheif itself rejects a newer plugin interface, and the plugin must
/// find all its symbols (libheif loads lazily, a missing one would only crash on first use).
void ensureInitialized() {
    static const bool initialized = [] {
        std::error_code error;
        const std::filesystem::path bundled =
            std::filesystem::read_symlink("/proc/self/exe", error).parent_path().parent_path() / "lib" / "heif-plugins";
        const bool useBundled = !error && std::getenv("LIBHEIF_PLUGIN_PATH") == nullptr &&
                                std::filesystem::is_directory(bundled, error);
        if (useBundled) {
            ::setenv("LIBHEIF_PLUGIN_PATH", bundled.c_str(), 0);
        }
        heif_init(nullptr);
        if (useBundled) {
            for (const char* dir : kSystemPluginDirs) {
                for (const char* name : kHevcPlugins) {
                    const std::filesystem::path plugin = std::filesystem::path(dir) / name;
                    if (std::filesystem::is_regular_file(plugin, error) && !std::filesystem::exists(bundled / name, error)) {
                        void* probe = ::dlopen(plugin.c_str(), RTLD_NOW | RTLD_LOCAL);
                        if (probe == nullptr) {
                            continue;
                        }
                        const heif_plugin_info* info = nullptr;
                        (void)heif_load_plugin(plugin.c_str(), &info);
                        ::dlclose(probe); // libheif holds its own handle
                    }
                }
            }
        }
        return true;
    }();
    (void)initialized;
}

template <typename T, void (*Free)(T*)>
struct Deleter {
    void operator()(T* p) const { Free(p); }
};
using Context = std::unique_ptr<heif_context, Deleter<heif_context, heif_context_free>>;
using Handle = std::unique_ptr<heif_image_handle, Deleter<const heif_image_handle, heif_image_handle_release>>;
using Image = std::unique_ptr<heif_image, Deleter<const heif_image, heif_image_release>>;
using Encoder = std::unique_ptr<heif_encoder, Deleter<heif_encoder, heif_encoder_release>>;
using DecodingOptions = std::unique_ptr<heif_decoding_options, Deleter<heif_decoding_options, heif_decoding_options_free>>;
using EncodingOptions = std::unique_ptr<heif_encoding_options, Deleter<heif_encoding_options, heif_encoding_options_free>>;
using Nclx = std::unique_ptr<heif_color_profile_nclx, Deleter<heif_color_profile_nclx, heif_nclx_color_profile_free>>;

/// Brands in the ftyp box: major brand and compatible brands.
bool hasBrand(ByteSpan head, std::initializer_list<const char*> brands) {
    if (head.size() < 16 || std::memcmp(head.data() + 4, "ftyp", 4) != 0) {
        return false;
    }
    const std::size_t boxSize = (std::size_t(head[0]) << 24) | (std::size_t(head[1]) << 16) |
                                (std::size_t(head[2]) << 8) | std::size_t(head[3]);
    const std::size_t end = std::min(head.size(), std::max<std::size_t>(boxSize, 16));
    auto matches = [&](std::size_t at) {
        return std::any_of(brands.begin(), brands.end(),
                           [&](const char* b) { return std::memcmp(head.data() + at, b, 4) == 0; });
    };
    if (matches(8)) {
        return true;
    }
    for (std::size_t at = 16; at + 4 <= end; at += 4) { // after major brand and minor version
        if (matches(at)) {
            return true;
        }
    }
    return false;
}

/// Metadata of the primary image: ICC profile, EXIF (without the 4-byte offset of HEIF), XMP.
core::ImageMetadata readMetadata(const heif_image_handle* handle) {
    core::ImageMetadata meta;
    const heif_color_profile_type profile = heif_image_handle_get_color_profile_type(handle);
    if (profile == heif_color_profile_type_prof || profile == heif_color_profile_type_rICC) {
        const std::size_t size = heif_image_handle_get_raw_color_profile_size(handle);
        meta.iccProfile.resize(size);
        if (size == 0 || heif_image_handle_get_raw_color_profile(handle, meta.iccProfile.data()).code != heif_error_Ok) {
            meta.iccProfile.clear();
        }
    }
    const int count = heif_image_handle_get_number_of_metadata_blocks(handle, nullptr);
    std::vector<heif_item_id> ids(std::size_t(std::max(count, 0)));
    heif_image_handle_get_list_of_metadata_block_IDs(handle, nullptr, ids.data(), count);
    for (const heif_item_id id : ids) {
        const std::string type = heif_image_handle_get_metadata_type(handle, id);
        const std::string contentType = heif_image_handle_get_metadata_content_type(handle, id);
        std::vector<std::uint8_t> data(heif_image_handle_get_metadata_size(handle, id));
        if (data.empty() || heif_image_handle_get_metadata(handle, id, data.data()).code != heif_error_Ok) {
            continue;
        }
        if (type == "Exif" && data.size() > 4 && meta.exif.empty()) {
            const std::size_t offset = (std::size_t(data[0]) << 24) | (std::size_t(data[1]) << 16) |
                                       (std::size_t(data[2]) << 8) | std::size_t(data[3]);
            if (4 + offset < data.size()) {
                meta.exif.assign(data.begin() + std::ptrdiff_t(4 + offset), data.end());
            }
        } else if (type == "mime" && contentType == "application/rdf+xml" && meta.xmp.empty()) {
            meta.xmp.assign(data.begin(), data.end());
        }
    }
    // libheif already turns the image as the file says: the EXIF orientation must not do it again.
    core::resetExifOrientation(meta.exif);
    return meta;
}

/// Messages are whole sentences, so that the user interface can translate them.
void check(const heif_error& e, const char* message) {
    if (e.code != heif_error_Ok) {
        throw FormatError(message);
    }
}

class HeifFileType final : public FileType {
public:
    HeifFileType(bool avif) : m_avif(avif) {}

    FileTypeInfo info() const override {
        ensureInitialized();
        const bool canSave = heif_have_encoder_for_format(format()) != 0;
        if (m_avif) {
            return {"avif", "AVIF", {"avif"}, {"image/avif"}, false, canSave};
        }
        return {"heic", "HEIC", {"heic", "heif", "hif"}, {"image/heic", "image/heif"}, false, canSave};
    }

    bool matchesSignature(ByteSpan head) const override {
        if (m_avif) {
            return hasBrand(head, {"avif", "avis"});
        }
        // HEVC brands; "mif1"/"msf1" alone are generic HEIF (also used by AVIF, checked first)
        return hasBrand(head, {"heic", "heix", "hevc", "hevx", "heim", "heis", "hevm", "hevs"}) ||
               (hasBrand(head, {"mif1", "msf1"}) && !hasBrand(head, {"avif", "avis"}));
    }

    PropertySchema saveOptions() const override {
        if (!m_avif) {
            return {Property::integer("quality", "Quality", 0, 100, 90)}; // as in the original
        }
        // Recorded from the original 5.2: quality 85, lossless, lossless alpha, encoder preset,
        // chroma subsampling 4:2:2. Left out: "keep tile size" and "premultiplied alpha"
        // (one tile, straight alpha). The preset entries are not verified ⚠︎
        return {Property::integer("quality", "Quality", 0, 100, 85), Property::flag("lossless", "Lossless", false),
                Property::flag("losslessAlpha", "Lossless alpha compression", true),
                Property::choice("preset", "Encoder preset", {"Fast", "Balanced", "Slow"}, 1),
                Property::choice("subsampling", "Chroma subsampling",
                                 {"4:4:4 (best quality)", "4:2:2", "4:2:0 (best compression)"}, 1)};
    }

    std::unique_ptr<core::Document> load(ByteSpan data) const override {
        ensureInitialized();
        const char* damaged =
            m_avif ? "The AVIF file is damaged or not supported." : "The HEIC file is damaged or not supported.";
        Context context(heif_context_alloc());
        check(heif_context_read_from_memory_without_copy(context.get(), data.data(), data.size(), nullptr), damaged);
        heif_image_handle* rawHandle = nullptr;
        check(heif_context_get_primary_image_handle(context.get(), &rawHandle), damaged);
        const Handle handle(rawHandle);
        checkImageSize(heif_image_handle_get_width(handle.get()), heif_image_handle_get_height(handle.get()));
        if (!heif_have_decoder_for_format(format())) {
            throw FormatError(m_avif ? "Opening AVIF needs the AV1 decoder of libheif (libheif-plugin-dav1d or -aomdec)."
                                     : "Opening HEIC needs the HEVC decoder of libheif, which is patented and therefore not included in the AppImage. Install it with your package manager: libheif-plugin-libde265 on Ubuntu or libheif-freeworld (RPM Fusion) on Fedora.");
        }
        heif_image* rawImage = nullptr;
        const DecodingOptions options(heif_decoding_options_alloc());
        check(heif_decode_image(handle.get(), &rawImage, heif_colorspace_RGB, heif_chroma_interleaved_RGBA, options.get()),
              damaged);
        const Image image(rawImage);
        const int width = heif_image_get_width(image.get(), heif_channel_interleaved);
        const int height = heif_image_get_height(image.get(), heif_channel_interleaved);
        checkImageSize(width, height);
        int stride = 0;
        const std::uint8_t* plane = heif_image_get_plane_readonly(image.get(), heif_channel_interleaved, &stride);
        if (plane == nullptr) {
            throw FormatError(damaged);
        }
        std::vector<core::ColorBgra> pixels(std::size_t(width) * std::size_t(height));
        for (int y = 0; y < height; ++y) {
            const std::uint8_t* src = plane + std::ptrdiff_t(y) * stride;
            core::ColorBgra* dst = pixels.data() + std::size_t(y) * std::size_t(width);
            for (int x = 0; x < width; ++x, src += 4) {
                dst[x] = core::ColorBgra::fromRgba(src[0], src[1], src[2], src[3]);
            }
        }
        return documentFromPixels({width, height}, std::move(pixels), 96, 96, readMetadata(handle.get()));
    }

    Bytes save(const core::Document& document, const PropertyValues& options) const override {
        ensureInitialized();
        const char* failed = m_avif ? "AVIF could not be created." : "HEIC could not be created.";
        const PropertyValues v = resolvedOptions(options);
        Context context(heif_context_alloc());
        heif_encoder* rawEncoder = nullptr;
        if (heif_context_get_encoder_for_format(context.get(), format(), &rawEncoder).code != heif_error_Ok) {
            throw FormatError(m_avif ? "Saving AVIF needs the AV1 encoder of libheif (libheif-plugin-aomenc)."
                                     : "Saving HEIC needs the HEVC encoder of libheif (libheif-plugin-x265).");
        }
        const Encoder encoder(rawEncoder);
        const bool lossless = m_avif && v.flag("lossless");
        if (m_avif) {
            static const char* const kChroma[] = {"444", "422", "420"};
            static constexpr int kSpeed[] = {8, 6, 4}; // aom speed for Fast, Balanced, Slow ⚠︎
            heif_encoder_set_parameter_string(encoder.get(), "chroma",
                                              lossless ? "444" : kChroma[std::clamp(v.choice("subsampling"), 0, 2)]);
            heif_encoder_set_parameter_integer(encoder.get(), "speed", kSpeed[std::clamp(v.choice("preset"), 0, 2)]);
            heif_encoder_set_parameter_boolean(encoder.get(), "lossless-alpha", lossless || v.flag("losslessAlpha"));
        }
        check(heif_encoder_set_lossy_quality(encoder.get(), std::clamp(v.integer("quality"), 0, 100)), failed);
        check(heif_encoder_set_lossless(encoder.get(), lossless ? 1 : 0), failed);

        const core::Size size = document.size();
        const std::vector<core::ColorBgra> pixels = core::flatten(document);
        const bool alpha = std::any_of(pixels.begin(), pixels.end(), [](core::ColorBgra c) { return c.a != 255; });
        heif_image* rawImage = nullptr;
        check(heif_image_create(size.width, size.height, heif_colorspace_RGB,
                                alpha ? heif_chroma_interleaved_RGBA : heif_chroma_interleaved_RGB, &rawImage), failed);
        const Image image(rawImage);
        check(heif_image_add_plane(image.get(), heif_channel_interleaved, size.width, size.height, 8), failed);
        int stride = 0;
        std::uint8_t* plane = heif_image_get_plane(image.get(), heif_channel_interleaved, &stride);
        for (int y = 0; y < size.height; ++y) {
            std::uint8_t* dst = plane + std::ptrdiff_t(y) * stride;
            const core::ColorBgra* src = pixels.data() + std::size_t(y) * std::size_t(size.width);
            for (int x = 0; x < size.width; ++x) {
                *dst++ = src[x].r;
                *dst++ = src[x].g;
                *dst++ = src[x].b;
                if (alpha) {
                    *dst++ = src[x].a;
                }
            }
        }
        const core::ImageMetadata& meta = document.metadata();
        if (!meta.iccProfile.empty()) {
            heif_image_set_raw_color_profile(image.get(), "prof", meta.iccProfile.data(), meta.iccProfile.size());
        }

        // Lossless only stays lossless without the RGB→YCbCr conversion: identity matrix, full range.
        const EncodingOptions encoding(heif_encoding_options_alloc());
        const Nclx nclx(heif_nclx_color_profile_alloc());
        nclx->color_primaries = heif_color_primaries_ITU_R_BT_709_5;
        nclx->transfer_characteristics = heif_transfer_characteristic_IEC_61966_2_1;
        nclx->matrix_coefficients =
            lossless ? heif_matrix_coefficients_RGB_GBR : heif_matrix_coefficients_ITU_R_BT_601_6;
        nclx->full_range_flag = 1;
        encoding->output_nclx_profile = nclx.get();
        heif_image_handle* rawHandle = nullptr;
        check(heif_context_encode_image(context.get(), image.get(), encoder.get(), encoding.get(), &rawHandle), failed);
        const Handle handle(rawHandle);
        if (!meta.exif.empty()) {
            heif_context_add_exif_metadata(context.get(), handle.get(), meta.exif.data(), int(meta.exif.size()));
        }
        if (!meta.xmp.empty()) {
            heif_context_add_XMP_metadata(context.get(), handle.get(), meta.xmp.data(), int(meta.xmp.size()));
        }

        Bytes out;
        heif_writer writer{};
        writer.writer_api_version = 1;
        writer.write = [](heif_context*, const void* chunk, size_t length, void* user) -> heif_error {
            auto* target = static_cast<Bytes*>(user);
            const auto* bytes = static_cast<const std::uint8_t*>(chunk);
            target->insert(target->end(), bytes, bytes + length);
            return heif_error{heif_error_Ok, heif_suberror_Unspecified, "ok"};
        };
        check(heif_context_write(context.get(), &writer, &out), failed);
        return out;
    }

private:
    heif_compression_format format() const { return m_avif ? heif_compression_AV1 : heif_compression_HEVC; }

    bool m_avif;
};

} // namespace

std::unique_ptr<FileType> createHeicFileType() { return std::make_unique<HeifFileType>(false); }
std::unique_ptr<FileType> createAvifFileType() { return std::make_unique<HeifFileType>(true); }

} // namespace zen::io
