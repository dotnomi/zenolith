// SPDX-License-Identifier: GPL-3.0-or-later
// Paint.NET document (.pdn), for interoperability only.
//
// Layout, observed in files of the reference version 5.2:
//   "PDN3" · length of the XML header (24 bit LE) · XML header (dimensions, layer count, preview PNG)
//   · 0x00 0x01 · NRBF stream (Document → LayerList → BitmapLayer → Surface → MemoryBlock)
//   · pixel data of all "deferred" MemoryBlocks in stream order:
//       format (1 byte, 0 = GZip blocks) · block size (uint32 BE) ·
//       blocks: number (uint32 BE) · length (uint32 BE) · GZip data
#include <zen/core/Compositor.h>
#include <zen/core/Resample.h>
#include <zen/io/FileTypeRegistry.h>
#include <zen/io/Nrbf.h>

#include <zlib.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <optional>

namespace zen::io {

namespace {

namespace n = nrbf;

// Version ID of the reference version; the original expects known library names.
constexpr const char* kVersion = "5.200.9775.2252";
constexpr std::array<int, 4> kVersionParts = {5, 200, 9775, 2252};
constexpr std::size_t kChunkSize = 256 * 1024;
const std::string kDataLib = std::string("PaintDotNet.Data, Version=") + kVersion + ", Culture=neutral, PublicKeyToken=null";
const std::string kCoreLib = std::string("PaintDotNet.Core, Version=") + kVersion + ", Culture=neutral, PublicKeyToken=null";
const std::string kKeyValue =
    "System.Collections.Generic.KeyValuePair`2[[System.String, mscorlib, Version=4.0.0.0, Culture=neutral, "
    "PublicKeyToken=b77a5c561934e089],[System.String, mscorlib, Version=4.0.0.0, Culture=neutral, "
    "PublicKeyToken=b77a5c561934e089]]";

constexpr std::array<const char*, core::kBlendModeCount> kBlendOps = {
    "NormalBlendOp",     "MultiplyBlendOp", "AdditiveBlendOp", "ColorBurnBlendOp", "ColorDodgeBlendOp",
    "ReflectBlendOp",    "GlowBlendOp",     "OverlayBlendOp",  "DifferenceBlendOp", "NegationBlendOp",
    "LightenBlendOp",    "DarkenBlendOp",   "ScreenBlendOp",   "XorBlendOp"};

std::uint32_t be32(ByteSpan d, std::size_t pos) {
    if (pos + 4 > d.size()) {
        throw FormatError("The file is incomplete.");
    }
    return std::uint32_t(d[pos]) << 24 | std::uint32_t(d[pos + 1]) << 16 | std::uint32_t(d[pos + 2]) << 8 |
           std::uint32_t(d[pos + 3]);
}

void putBe32(Bytes& out, std::uint32_t v) {
    for (int s = 24; s >= 0; s -= 8) {
        out.push_back(static_cast<std::uint8_t>(v >> s));
    }
}

/// Decompress GZip, exactly `expected` bytes.
void gunzip(ByteSpan in, std::uint8_t* out, std::size_t expected) {
    z_stream z{};
    if (inflateInit2(&z, 16 + MAX_WBITS) != Z_OK) {
        throw FormatError("Decompression not possible.");
    }
    z.next_in = const_cast<Bytef*>(in.data());
    z.avail_in = static_cast<uInt>(in.size());
    z.next_out = out;
    z.avail_out = static_cast<uInt>(expected);
    const int rc = inflate(&z, Z_FINISH);
    const std::size_t produced = expected - z.avail_out;
    inflateEnd(&z);
    if ((rc != Z_STREAM_END && rc != Z_OK && rc != Z_BUF_ERROR) || produced != expected) {
        throw FormatError("The pixel data is damaged.");
    }
}

Bytes gzip(const std::uint8_t* data, std::size_t size) {
    z_stream z{};
    if (deflateInit2(&z, Z_DEFAULT_COMPRESSION, Z_DEFLATED, 16 + MAX_WBITS, 8, Z_DEFAULT_STRATEGY) != Z_OK) {
        throw FormatError("Compression not possible.");
    }
    Bytes out(deflateBound(&z, static_cast<uLong>(size)) + 32);
    z.next_in = const_cast<Bytef*>(data);
    z.avail_in = static_cast<uInt>(size);
    z.next_out = out.data();
    z.avail_out = static_cast<uInt>(out.size());
    const int rc = deflate(&z, Z_FINISH);
    out.resize(out.size() - z.avail_out);
    deflateEnd(&z);
    if (rc != Z_STREAM_END) {
        throw FormatError("Compression failed.");
    }
    return out;
}

std::string base64(const Bytes& data) {
    static constexpr char table[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    out.reserve((data.size() + 2) / 3 * 4);
    for (std::size_t i = 0; i < data.size(); i += 3) {
        const std::uint32_t b = std::uint32_t(data[i]) << 16 | (i + 1 < data.size() ? std::uint32_t(data[i + 1]) << 8 : 0) |
                                (i + 2 < data.size() ? std::uint32_t(data[i + 2]) : 0);
        out += table[b >> 18 & 63];
        out += table[b >> 12 & 63];
        out += i + 1 < data.size() ? table[b >> 6 & 63] : '=';
        out += i + 2 < data.size() ? table[b & 63] : '=';
    }
    return out;
}

std::optional<Bytes> unbase64(std::string_view text) {
    Bytes out;
    std::uint32_t acc = 0;
    int bits = 0;
    for (const char c : text) {
        int v = -1;
        if (c >= 'A' && c <= 'Z') v = c - 'A';
        else if (c >= 'a' && c <= 'z') v = c - 'a' + 26;
        else if (c >= '0' && c <= '9') v = c - '0' + 52;
        else if (c == '+') v = 62;
        else if (c == '/') v = 63;
        else if (c == '=') break;
        else return std::nullopt;
        acc = acc << 6 | std::uint32_t(v);
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            out.push_back(static_cast<std::uint8_t>(acc >> bits));
        }
    }
    return out;
}

/// Value of an XML attribute in a short element (without a full XML parser).
std::optional<std::string> attribute(std::string_view element, std::string_view name) {
    const std::string key = " " + std::string(name) + "=\"";
    const auto start = element.find(key);
    if (start == std::string_view::npos) {
        return std::nullopt;
    }
    const auto from = start + key.size();
    const auto end = element.find('"', from);
    if (end == std::string_view::npos) {
        return std::nullopt;
    }
    return std::string(element.substr(from, end - from));
}

/// DPI from the document's EXIF metadata (tags 282/283 as rationals, 296 = unit),
/// plus the color profile (tag 34675, InterColorProfile).
void readResolution(const n::Stream& s, const n::Object& doc, double& dpiX, double& dpiY, core::ImageMetadata& meta) {
    const n::Object* items = s.resolve(doc.member("userMetadataItems"));
    if (!items) {
        return;
    }
    std::optional<double> x;
    std::optional<double> y;
    int unit = 2;
    for (const n::Value& element : items->elements) {
        const n::Object* pair = s.resolve(&element);
        if (!pair) {
            continue;
        }
        const std::string value = s.string(pair->member("value"));
        const auto id = attribute(value, "id");
        const auto raw = attribute(value, "value");
        if (!id || !raw) {
            continue;
        }
        const auto bytes = unbase64(*raw);
        if (!bytes) {
            continue;
        }
        auto u32 = [&](std::size_t at) {
            return std::uint32_t((*bytes)[at]) | std::uint32_t((*bytes)[at + 1]) << 8 |
                   std::uint32_t((*bytes)[at + 2]) << 16 | std::uint32_t((*bytes)[at + 3]) << 24;
        };
        if ((*id == "282" || *id == "283") && bytes->size() >= 8 && u32(4) != 0) {
            (*id == "282" ? x : y) = double(u32(0)) / double(u32(4));
        } else if (*id == "296" && bytes->size() >= 2) {
            unit = (*bytes)[0] | (*bytes)[1] << 8;
        } else if (*id == "34675" && meta.iccProfile.empty()) {
            meta.iccProfile = *bytes;
        }
    }
    const double factor = unit == 3 ? 2.54 : 1.0; // centimeters → inches
    if (x && *x > 0) {
        dpiX = *x * factor;
    }
    if (y && *y > 0) {
        dpiY = *y * factor;
    }
}

core::BlendMode blendModeOf(const n::Stream& s, const n::Object& layer, const n::Object* props) {
    if (props) {
        if (const n::Object* mode = s.resolve(props->member("blendMode"))) {
            if (const n::Value* v = mode->member("value__")) {
                const std::int64_t i = v->asInt();
                if (i >= 0 && i < core::kBlendModeCount) {
                    return core::BlendMode(i);
                }
            }
        }
    }
    // Older files: only the blend op class
    if (const n::Object* bitmapProps = s.resolve(layer.member("properties"))) {
        if (const n::Object* op = s.resolve(bitmapProps->member("blendOp"))) {
            for (int i = 0; i < core::kBlendModeCount; ++i) {
                if (op->className.ends_with(std::string("+") + kBlendOps[std::size_t(i)])) {
                    return core::BlendMode(i);
                }
            }
        }
    }
    return core::BlendMode::Normal;
}

class PdnFileType final : public FileType {
public:
    FileTypeInfo info() const override {
        return {"pdn", "Paint.NET Image", {"pdn"}, {"image/x-pdn"}, true, true};
    }

    bool matchesSignature(ByteSpan head) const override {
        return head.size() >= 4 && std::memcmp(head.data(), "PDN3", 4) == 0;
    }

    std::unique_ptr<core::Document> load(ByteSpan data) const override {
        if (!matchesSignature(data) || data.size() < 7) {
            throw FormatError("Not a Paint.NET file.");
        }
        const std::size_t headerLength = std::size_t(data[4]) | std::size_t(data[5]) << 8 | std::size_t(data[6]) << 16;
        std::size_t pos = 7 + headerLength;
        if (pos + 2 > data.size()) {
            throw FormatError("The file is incomplete.");
        }
        if (data[pos] == 0x1f && data[pos + 1] == 0x8b) {
            throw FormatError("Files from very old Paint.NET versions are not supported.");
        }
        if (data[pos] != 0x00 || data[pos + 1] != 0x01) {
            throw FormatError("Unknown variant of the Paint.NET format.");
        }
        const n::Stream s = n::read(data, pos + 2);

        const n::Object* doc = s.root();
        if (!doc || !doc->className.ends_with("Document")) {
            throw FormatError("The file does not contain a Paint.NET document.");
        }
        const std::int64_t width = doc->member("width") ? doc->member("width")->asInt() : 0;
        const std::int64_t height = doc->member("height") ? doc->member("height")->asInt() : 0;
        checkImageSize(width, height);
        const core::Size size{int(width), int(height)};

        // Pixel data of all deferred memory blocks, in stream order
        std::map<std::int32_t, Bytes> blocks;
        std::size_t at = s.end;
        for (const std::int32_t id : s.objectOrder) {
            const n::Object* block = s.object(id);
            if (!block || !block->className.ends_with("MemoryBlock")) {
                continue;
            }
            const n::Value* deferred = block->member("deferred");
            if (!deferred || !deferred->asBool()) {
                continue;
            }
            const std::int64_t length = block->member("length64") ? block->member("length64")->asInt() : -1;
            if (length < 0 || std::uint64_t(length) > std::uint64_t(width) * std::uint64_t(height) * 4) {
                throw FormatError("Invalid size of the pixel data.");
            }
            blocks[id] = readBlock(data, at, std::size_t(length));
        }

        auto out = std::make_unique<core::Document>(size);
        const n::Object* list = s.resolve(doc->member("layers"));
        const n::Object* items = list ? s.resolve(list->member("ArrayList+_items")) : nullptr;
        const std::int64_t count = list && list->member("ArrayList+_size") ? list->member("ArrayList+_size")->asInt() : 0;
        if (!items || count < 1 || count > std::int64_t(items->elements.size())) {
            throw FormatError("The file contains no layers.");
        }
        std::vector<core::ColorBgra> row(static_cast<std::size_t>(width));
        for (std::int64_t i = 0; i < count; ++i) {
            const n::Object* layer = s.resolve(&items->elements[std::size_t(i)]);
            if (!layer) {
                throw FormatError("A layer is missing.");
            }
            const n::Object* props = s.resolve(layer->member("Layer+properties"));
            const n::Object* surface = s.resolve(layer->member("surface"));
            const n::Object* scan0 = surface ? s.resolve(surface->member("scan0")) : nullptr;
            if (!props || !surface || !scan0) {
                throw FormatError("A layer is incomplete.");
            }
            const std::int64_t sw = surface->member("width") ? surface->member("width")->asInt() : 0;
            const std::int64_t sh = surface->member("height") ? surface->member("height")->asInt() : 0;
            const std::int64_t stride = surface->member("stride") ? surface->member("stride")->asInt() : 0;
            const auto it = blocks.find(scan0->id);
            if (sw != width || sh != height || stride < width * 4 || it == blocks.end() ||
                std::uint64_t(it->second.size()) < std::uint64_t(stride) * std::uint64_t(height - 1) + std::uint64_t(width) * 4) {
                throw FormatError("Layer size and pixel data do not match.");
            }
            core::Layer l;
            l.name = s.string(props->member("name"));
            l.visible = props->member("visible") ? props->member("visible")->asBool() : true;
            l.opacity = static_cast<std::uint8_t>(
                std::clamp<std::int64_t>(props->member("opacity") ? props->member("opacity")->asInt() : 255, 0, 255));
            l.blendMode = blendModeOf(s, *layer, props);
            l.surface = core::TiledSurface(size);
            for (int y = 0; y < size.height; ++y) {
                std::memcpy(row.data(), it->second.data() + std::size_t(y) * std::size_t(stride), row.size() * 4);
                l.surface.writeRect({0, y, size.width, 1}, row.data(), size.width);
            }
            out->addLayer(std::move(l));
        }
        double dpiX = 96;
        double dpiY = 96;
        core::ImageMetadata meta;
        readResolution(s, *doc, dpiX, dpiY, meta);
        out->setDpi(dpiX, dpiY);
        out->setMetadata(std::move(meta));
        out->setActiveLayerIndex(out->layerCount() - 1);
        out->history().setBase("Open", "open");
        return out;
    }

    Bytes save(const core::Document& document, const PropertyValues& /*options*/) const override {
        const core::Size size = document.size();
        Bytes out = {'P', 'D', 'N', '3'};
        const std::string xml = headerXml(document);
        if (xml.size() >= (1u << 24)) {
            throw FormatError("The file header is too large.");
        }
        out.push_back(static_cast<std::uint8_t>(xml.size()));
        out.push_back(static_cast<std::uint8_t>(xml.size() >> 8));
        out.push_back(static_cast<std::uint8_t>(xml.size() >> 16));
        out.insert(out.end(), xml.begin(), xml.end());
        out.push_back(0x00);
        out.push_back(0x01);
        const Bytes stream = serialize(document);
        out.insert(out.end(), stream.begin(), stream.end());
        // Pixel data per layer, in the same order as the MemoryBlocks in the stream
        std::vector<core::ColorBgra> pixels(static_cast<std::size_t>(size.width) * static_cast<std::size_t>(size.height));
        for (const core::Layer& layer : document.layers()) {
            layer.surface.readRect(core::Rect::fromSize(size), pixels.data(), size.width);
            writeBlock(out, reinterpret_cast<const std::uint8_t*>(pixels.data()), pixels.size() * 4);
        }
        return out;
    }

private:
    static Bytes readBlock(ByteSpan data, std::size_t& at, std::size_t length) {
        if (at >= data.size()) {
            throw FormatError("The pixel data is missing.");
        }
        const std::uint8_t format = data[at++];
        const std::uint32_t chunkSize = be32(data, at);
        at += 4;
        if (chunkSize == 0) {
            throw FormatError("Invalid block size.");
        }
        Bytes block(length);
        const std::size_t chunks = (length + chunkSize - 1) / chunkSize;
        std::vector<bool> seen(chunks, false);
        for (std::size_t k = 0; k < chunks; ++k) {
            const std::uint32_t number = be32(data, at);
            const std::uint32_t dataSize = be32(data, at + 4);
            at += 8;
            if (number >= chunks || seen[number] || dataSize > data.size() - at) {
                throw FormatError("The pixel data is damaged.");
            }
            seen[number] = true;
            const std::size_t offset = std::size_t(number) * chunkSize;
            const std::size_t expected = std::min<std::size_t>(chunkSize, length - offset);
            if (format == 0) {
                gunzip(data.subspan(at, dataSize), block.data() + offset, expected);
            } else if (format == 1 && dataSize == expected) { // uncompressed ⚠︎ not verified against files
                std::memcpy(block.data() + offset, data.data() + at, expected);
            } else {
                throw FormatError("Unknown pixel data format.");
            }
            at += dataSize;
        }
        return block;
    }

    static void writeBlock(Bytes& out, const std::uint8_t* data, std::size_t length) {
        out.push_back(0); // GZip blocks
        putBe32(out, kChunkSize);
        for (std::size_t offset = 0, number = 0; offset < length; offset += kChunkSize, ++number) {
            const Bytes packed = gzip(data + offset, std::min(kChunkSize, length - offset));
            putBe32(out, static_cast<std::uint32_t>(number));
            putBe32(out, static_cast<std::uint32_t>(packed.size()));
            out.insert(out.end(), packed.begin(), packed.end());
        }
    }

    static std::string headerXml(const core::Document& document) {
        const core::Size size = document.size();
        // Preview at most 256 px on the longer side ⚠︎ the original's limit is not verified
        const double scale = std::min(1.0, 256.0 / std::max(size.width, size.height));
        const core::Size thumb{std::max(1, int(std::lround(size.width * scale))),
                               std::max(1, int(std::lround(size.height * scale)))};
        core::ImageBuffer flat(size);
        flat.pixels = core::flatten(document);
        const core::ImageBuffer small =
            thumb == size ? flat : core::resample(flat, thumb, core::ResamplingMode::Fant, false);
        const auto png = createPngFileType();
        const auto thumbDoc = documentFromPixels(thumb, small.pixels.data(), 96, 96);
        const std::string encoded = base64(png->save(*thumbDoc, {}));
        return "<pdnImage width=\"" + std::to_string(size.width) + "\" height=\"" + std::to_string(size.height) +
               "\" layers=\"" + std::to_string(document.layerCount()) + "\" savedWithVersion=\"" + kVersion +
               "\"><custom><thumb png=\"" + encoded + "\" /></custom></pdnImage>";
    }

    /// EXIF entries for the resolution, as the reference version writes them.
    static std::vector<std::pair<std::string, std::string>> metadata(const core::Document& document) {
        auto rational = [](double dpi) {
            dpi = std::max(1.0, dpi);
            const bool whole = std::abs(dpi - std::round(dpi)) < 1e-9; // like the original: 96/1
            const auto num = static_cast<std::uint32_t>(std::lround(whole ? dpi : dpi * 1000));
            const std::uint32_t den = whole ? 1u : 1000u;
            Bytes b;
            for (const std::uint32_t v : {num, den}) {
                for (int i = 0; i < 4; ++i) {
                    b.push_back(static_cast<std::uint8_t>(v >> (8 * i)));
                }
            }
            return base64(b);
        };
        auto exif = [](int id, int len, int type, const std::string& value) {
            return "<exif id=\"" + std::to_string(id) + "\" len=\"" + std::to_string(len) + "\" type=\"" +
                   std::to_string(type) + "\" value=\"" + value + "\" />";
        };
        std::vector<std::pair<std::string, std::string>> items{
            {"$exif.tag0[0]", exif(282, 8, 5, rational(document.dpiX()))},
            {"$exif.tag1[0]", exif(283, 8, 5, rational(document.dpiY()))},
            {"$exif.tag2[0]", exif(296, 2, 3, base64({2, 0}))},
            {"$exif.tag3[34665]", exif(40961, 2, 3, base64({1, 0}))}};
        // Color profile as EXIF tag InterColorProfile (type 7 = UNDEFINED) ⚠︎ storage in the original unconfirmed
        const auto& icc = document.metadata().iccProfile;
        if (!icc.empty()) {
            items.emplace_back("$exif.tag4[0]", exif(34675, int(icc.size()), 7, base64(icc)));
        }
        return items;
    }

    static Bytes serialize(const core::Document& document) {
        using n::BinaryType;
        using n::Primitive;
        const core::Size size = document.size();
        const int layerCount = document.layerCount();
        const auto meta = metadata(document);

        // Assign object IDs up front (references also point forward).
        std::int32_t next = 1;
        const std::int32_t docId = next++;
        const std::int32_t listId = next++;
        const std::int32_t versionId = next++;
        const std::int32_t metaId = next++;
        const std::int32_t itemsId = next++;
        const std::int32_t emptyMetaId = next++;
        struct Ids {
            std::int32_t layer, bitmapProps, surface, props, blendOp, block, name, mode;
        };
        std::vector<Ids> ids;
        for (int i = 0; i < layerCount; ++i) {
            ids.push_back({next, next + 1, next + 2, next + 3, next + 4, next + 5, next + 6, -(next + 7)});
            next += 8;
        }

        const n::ClassDef documentDef{
            "PaintDotNet.Document",
            kDataLib,
            {{"isDisposed", BinaryType::Primitive, Primitive::Boolean, {}, {}},
             {"layers", BinaryType::Class, {}, "PaintDotNet.LayerList", kDataLib},
             {"width", BinaryType::Primitive, Primitive::Int32, {}, {}},
             {"height", BinaryType::Primitive, Primitive::Int32, {}, {}},
             {"savedWith", BinaryType::SystemClass, {}, "System.Version", {}},
             {"userMetadataItems", BinaryType::SystemClass, {}, kKeyValue + "[]", {}}}};
        const n::ClassDef listDef{"PaintDotNet.LayerList",
                                  kDataLib,
                                  {{"parent", BinaryType::Class, {}, "PaintDotNet.Document", kDataLib},
                                   {"ArrayList+_items", BinaryType::ObjectArray, {}, {}, {}},
                                   {"ArrayList+_size", BinaryType::Primitive, Primitive::Int32, {}, {}},
                                   {"ArrayList+_version", BinaryType::Primitive, Primitive::Int32, {}, {}}}};
        const n::ClassDef versionDef{"System.Version",
                                     {},
                                     {{"_Major", BinaryType::Primitive, Primitive::Int32, {}, {}},
                                      {"_Minor", BinaryType::Primitive, Primitive::Int32, {}, {}},
                                      {"_Build", BinaryType::Primitive, Primitive::Int32, {}, {}},
                                      {"_Revision", BinaryType::Primitive, Primitive::Int32, {}, {}}}};
        const n::ClassDef pairDef{kKeyValue,
                                  {},
                                  {{"key", BinaryType::String, {}, {}, {}}, {"value", BinaryType::String, {}, {}, {}}}};
        const n::ClassDef layerDef{
            "PaintDotNet.BitmapLayer",
            kDataLib,
            {{"properties", BinaryType::Class, {}, "PaintDotNet.BitmapLayer+BitmapLayerProperties", kDataLib},
             {"surface", BinaryType::Class, {}, "PaintDotNet.Surface", kCoreLib},
             {"Layer+isDisposed", BinaryType::Primitive, Primitive::Boolean, {}, {}},
             {"Layer+width", BinaryType::Primitive, Primitive::Int32, {}, {}},
             {"Layer+height", BinaryType::Primitive, Primitive::Int32, {}, {}},
             {"Layer+properties", BinaryType::Class, {}, "PaintDotNet.Layer+LayerProperties", kDataLib}}};
        auto blendOpName = [](core::BlendMode m) {
            return std::string("PaintDotNet.UserBlendOps+") + kBlendOps[std::size_t(m)];
        };
        const n::ClassDef surfaceDef{"PaintDotNet.Surface",
                                     kCoreLib,
                                     {{"width", BinaryType::Primitive, Primitive::Int32, {}, {}},
                                      {"height", BinaryType::Primitive, Primitive::Int32, {}, {}},
                                      {"stride", BinaryType::Primitive, Primitive::Int32, {}, {}},
                                      {"scan0", BinaryType::Class, {}, "PaintDotNet.MemoryBlock", kCoreLib}}};
        const n::ClassDef propsDef{"PaintDotNet.Layer+LayerProperties",
                                   kDataLib,
                                   {{"name", BinaryType::String, {}, {}, {}},
                                    {"userMetadataItems", BinaryType::SystemClass, {}, kKeyValue + "[]", {}},
                                    {"visible", BinaryType::Primitive, Primitive::Boolean, {}, {}},
                                    {"isBackground", BinaryType::Primitive, Primitive::Boolean, {}, {}},
                                    {"opacity", BinaryType::Primitive, Primitive::Byte, {}, {}},
                                    {"blendMode", BinaryType::Class, {}, "PaintDotNet.LayerBlendMode", kCoreLib}}};
        const n::ClassDef modeDef{"PaintDotNet.LayerBlendMode",
                                  kCoreLib,
                                  {{"value__", BinaryType::Primitive, Primitive::Int32, {}, {}}}};
        const n::ClassDef blockDef{"PaintDotNet.MemoryBlock",
                                   kCoreLib,
                                   {{"length64", BinaryType::Primitive, Primitive::Int64, {}, {}},
                                    {"hasParent", BinaryType::Primitive, Primitive::Boolean, {}, {}},
                                    {"deferred", BinaryType::Primitive, Primitive::Boolean, {}, {}}}};

        n::Writer w;
        // Library IDs after all object and string IDs
        w.setFirstLibraryId(next + 2 * std::int32_t(meta.size()) + 2 * layerCount + 16);
        w.header(docId);
        w.beginClass(docId, documentDef);
        w.primitive(false);
        w.reference(listId);
        w.primitive(std::int32_t(size.width));
        w.primitive(std::int32_t(size.height));
        w.reference(versionId);
        w.reference(metaId);

        w.beginClass(listId, listDef);
        w.reference(docId);
        w.reference(itemsId);
        w.primitive(std::int32_t(layerCount));
        w.primitive(std::int32_t(layerCount));

        w.beginClass(versionId, versionDef);
        for (const int part : kVersionParts) {
            w.primitive(std::int32_t(part));
        }

        std::int32_t stringId = next;
        std::int32_t pairId = -(next + 1000000);
        w.binaryArrayOfSystemClass(metaId, std::int32_t(meta.size()), kKeyValue);
        for (const auto& [key, value] : meta) {
            w.beginClass(pairId--, pairDef);
            w.string(stringId++, key);
            w.string(stringId++, value);
        }

        // ArrayList capacity at least 4, as in the original ⚠︎
        const std::int32_t capacity = std::max(4, layerCount);
        w.arraySingleObject(itemsId, capacity);
        for (const Ids& i : ids) {
            w.reference(i.layer);
        }
        w.nullMultiple(capacity - layerCount);

        for (int k = 0; k < layerCount; ++k) {
            w.beginClass(ids[std::size_t(k)].layer, layerDef);
            w.reference(ids[std::size_t(k)].bitmapProps);
            w.reference(ids[std::size_t(k)].surface);
            w.primitive(false);
            w.primitive(std::int32_t(size.width));
            w.primitive(std::int32_t(size.height));
            w.reference(ids[std::size_t(k)].props);
        }
        bool emptyMetaWritten = false;
        for (int k = 0; k < layerCount; ++k) {
            const core::Layer& layer = document.layer(k);
            const Ids& i = ids[std::size_t(k)];
            const n::ClassDef bitmapPropsDef{"PaintDotNet.BitmapLayer+BitmapLayerProperties",
                                             kDataLib,
                                             {{"blendOp", BinaryType::Class, {}, blendOpName(layer.blendMode), kDataLib}}};
            w.beginClass(i.bitmapProps, bitmapPropsDef);
            w.reference(i.blendOp);
            w.beginClass(i.surface, surfaceDef);
            w.primitive(std::int32_t(size.width));
            w.primitive(std::int32_t(size.height));
            w.primitive(std::int32_t(size.width * 4));
            w.reference(i.block);
            w.beginClass(i.props, propsDef);
            w.string(i.name, layer.name);
            w.reference(emptyMetaId);
            w.primitive(layer.visible);
            w.primitive(false); // isBackground: the reference version writes false even for the bottom layer
            w.primitive(std::uint8_t(layer.opacity));
            w.beginClass(i.mode, modeDef);
            w.primitive(std::int32_t(layer.blendMode));
        }
        for (int k = 0; k < layerCount; ++k) {
            const core::Layer& layer = document.layer(k);
            const Ids& i = ids[std::size_t(k)];
            w.beginClass(i.blendOp, {blendOpName(layer.blendMode), kDataLib, {}});
            w.beginClass(i.block, blockDef);
            w.primitive(std::int64_t(size.width) * size.height * 4);
            w.primitive(false);
            w.primitive(true);
            if (!emptyMetaWritten) {
                w.binaryArrayOfSystemClass(emptyMetaId, 0, kKeyValue);
                emptyMetaWritten = true;
            }
        }
        w.messageEnd();
        return w.take();
    }
};

} // namespace

std::unique_ptr<FileType> createPdnFileType() { return std::make_unique<PdnFileType>(); }

} // namespace zen::io
