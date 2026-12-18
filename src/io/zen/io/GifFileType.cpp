// SPDX-License-Identifier: GPL-3.0-or-later
// GIF, fully self-implemented (LZW per the GIF89a specification).
// Reading: first image (like the original ⚠︎) placed on the logical screen, global and
// local color table, interlacing, transparency from the Graphic Control Extension.
// Writing: GIF89a with at most 256 colors (quantization as in the original's dialog).
#include <zen/core/Compositor.h>
#include <zen/io/FileTypeRegistry.h>
#include <zen/io/SaveOptions.h>

#include <algorithm>
#include <array>
#include <cstring>
#include <unordered_map>

namespace zen::io {

namespace {

class Cursor {
public:
    explicit Cursor(ByteSpan data) : m_data(data) {}
    std::uint8_t u8() {
        if (m_pos >= m_data.size()) {
            throw FormatError("The GIF file is incomplete.");
        }
        return m_data[m_pos++];
    }
    std::uint16_t u16() {
        const std::uint16_t lo = u8();
        return std::uint16_t(lo | (std::uint16_t(u8()) << 8));
    }
    void skip(std::size_t n) {
        if (n > m_data.size() - m_pos) {
            throw FormatError("The GIF file is incomplete.");
        }
        m_pos += n;
    }
    /// Reads a sequence of data sub-blocks (length + data, terminated by length 0).
    Bytes subBlocks() {
        Bytes out;
        for (;;) {
            const std::uint8_t n = u8();
            if (n == 0) {
                return out;
            }
            if (n > m_data.size() - m_pos) {
                throw FormatError("The GIF file is incomplete.");
            }
            out.insert(out.end(), m_data.begin() + std::ptrdiff_t(m_pos), m_data.begin() + std::ptrdiff_t(m_pos + n));
            m_pos += n;
        }
    }
    void skipSubBlocks() {
        for (;;) {
            const std::uint8_t n = u8();
            if (n == 0) {
                return;
            }
            skip(n);
        }
    }
    [[nodiscard]] bool atEnd() const { return m_pos >= m_data.size(); }

private:
    ByteSpan m_data;
    std::size_t m_pos = 0;
};

std::vector<core::ColorBgra> readColorTable(Cursor& c, int size) {
    std::vector<core::ColorBgra> table(static_cast<std::size_t>(size));
    for (auto& e : table) {
        e.r = c.u8();
        e.g = c.u8();
        e.b = c.u8();
        e.a = 255;
    }
    return table;
}

/// LZW decoding; returns at most `count` indices (missing ones stay 0).
std::vector<std::uint8_t> lzwDecode(const Bytes& data, int minCodeSize, std::size_t count) {
    if (minCodeSize < 2 || minCodeSize > 8) {
        throw FormatError("The GIF file is damaged (invalid LZW code size).");
    }
    std::vector<std::uint8_t> out;
    out.reserve(count);
    const int clear = 1 << minCodeSize;
    const int end = clear + 1;
    // Table as prefix chain: prefix[code], suffix[code], length
    std::array<std::uint16_t, 4096> prefix{};
    std::array<std::uint8_t, 4096> suffix{};
    std::array<std::uint16_t, 4096> length{};
    for (int i = 0; i < clear; ++i) {
        suffix[std::size_t(i)] = std::uint8_t(i);
        length[std::size_t(i)] = 1;
    }
    int codeSize = minCodeSize + 1;
    int next = end + 1;
    int previous = -1;
    std::uint32_t bits = 0;
    int bitCount = 0;
    std::size_t pos = 0;
    std::vector<std::uint8_t> stack(4096);

    auto emit = [&](int code) -> std::uint8_t {
        const int len = length[std::size_t(code)];
        int c = code;
        for (int i = len - 1; i >= 0; --i) {
            stack[std::size_t(i)] = suffix[std::size_t(c)];
            c = prefix[std::size_t(c)];
        }
        for (int i = 0; i < len && out.size() < count; ++i) {
            out.push_back(stack[std::size_t(i)]);
        }
        return stack[0];
    };

    while (out.size() < count) {
        while (bitCount < codeSize) {
            if (pos >= data.size()) {
                out.resize(count, 0); // truncated file: leave the rest empty
                return out;
            }
            bits |= std::uint32_t(data[pos++]) << bitCount;
            bitCount += 8;
        }
        const int code = int(bits & ((1u << codeSize) - 1));
        bits >>= codeSize;
        bitCount -= codeSize;
        if (code == clear) {
            codeSize = minCodeSize + 1;
            next = end + 1;
            previous = -1;
            continue;
        }
        if (code == end) {
            break;
        }
        if (previous < 0) {
            if (code >= clear) {
                throw FormatError("The GIF file is damaged (LZW).");
            }
            emit(code);
            previous = code;
            continue;
        }
        std::uint8_t first = 0;
        if (code < next) {
            first = emit(code);
        } else if (code == next) {
            // KwKwK case: previous string + its first character
            const std::uint8_t f = emit(previous);
            if (out.size() < count) {
                out.push_back(f);
            }
            first = f;
        } else {
            throw FormatError("The GIF file is damaged (LZW).");
        }
        if (next < 4096) {
            prefix[std::size_t(next)] = std::uint16_t(previous);
            suffix[std::size_t(next)] = first;
            length[std::size_t(next)] = std::uint16_t(length[std::size_t(previous)] + 1);
            ++next;
            if (next == (1 << codeSize) && codeSize < 12) {
                ++codeSize;
            }
        }
        previous = code;
    }
    out.resize(count, 0);
    return out;
}

/// LZW encoding with variable code size; a clear code follows when the table is full.
Bytes lzwEncode(const std::vector<std::uint8_t>& indices, int minCodeSize) {
    Bytes out;
    const int clear = 1 << minCodeSize;
    const int end = clear + 1;
    int codeSize = minCodeSize + 1;
    int next = end + 1;
    std::uint32_t bits = 0;
    int bitCount = 0;
    auto put = [&](int code) {
        bits |= std::uint32_t(code) << bitCount;
        bitCount += codeSize;
        while (bitCount >= 8) {
            out.push_back(std::uint8_t(bits & 0xFF));
            bits >>= 8;
            bitCount -= 8;
        }
    };
    std::unordered_map<std::uint32_t, std::uint16_t> table;
    table.reserve(8192);
    put(clear);
    if (indices.empty()) {
        put(end);
        if (bitCount > 0) {
            out.push_back(std::uint8_t(bits & 0xFF));
        }
        return out;
    }
    int current = indices[0];
    for (std::size_t i = 1; i < indices.size(); ++i) {
        const std::uint8_t k = indices[i];
        const std::uint32_t key = (std::uint32_t(current) << 8) | k;
        const auto it = table.find(key);
        if (it != table.end()) {
            current = it->second;
            continue;
        }
        put(current);
        if (next < 4096) {
            table.emplace(key, std::uint16_t(next));
            ++next;
            if (next > (1 << codeSize) && codeSize < 12) {
                ++codeSize;
            }
        } else {
            put(clear);
            table.clear();
            codeSize = minCodeSize + 1;
            next = end + 1;
        }
        current = k;
    }
    put(current);
    put(end);
    if (bitCount > 0) {
        out.push_back(std::uint8_t(bits & 0xFF));
    }
    return out;
}

void putU16(Bytes& out, std::uint16_t v) {
    out.push_back(std::uint8_t(v & 0xFF));
    out.push_back(std::uint8_t(v >> 8));
}

class GifFileType final : public FileType {
public:
    FileTypeInfo info() const override { return {"gif", "GIF", {"gif"}, {"image/gif"}, false, true}; }

    bool matchesSignature(ByteSpan head) const override {
        return head.size() >= 6 && (std::memcmp(head.data(), "GIF87a", 6) == 0 || std::memcmp(head.data(), "GIF89a", 6) == 0);
    }

    PropertySchema saveOptions() const override {
        PropertySchema s;
        saveopt::addQuantizer(s, true);
        s.push_back(saveopt::convertToSrgb());
        return s;
    }

    std::unique_ptr<core::Document> load(ByteSpan data) const override {
        Cursor c(data);
        c.skip(6);
        const int screenW = c.u16();
        const int screenH = c.u16();
        const std::uint8_t flags = c.u8();
        c.u8(); // background color (the original fills transparent ⚠︎)
        c.u8(); // aspect ratio
        std::vector<core::ColorBgra> global;
        if (flags & 0x80) {
            global = readColorTable(c, 2 << (flags & 7));
        }
        int transparent = -1;
        for (;;) {
            const std::uint8_t block = c.u8();
            if (block == 0x3B) {
                throw FormatError("The GIF file contains no image.");
            }
            if (block == 0x21) {
                const std::uint8_t label = c.u8();
                if (label == 0xF9) {
                    const Bytes gce = c.subBlocks();
                    if (gce.size() >= 4) {
                        transparent = (gce[0] & 1) ? gce[3] : -1;
                    }
                } else {
                    c.skipSubBlocks();
                }
                continue;
            }
            if (block != 0x2C) {
                throw FormatError("The GIF file is damaged (unknown block).");
            }
            const int left = c.u16();
            const int top = c.u16();
            const int w = c.u16();
            const int h = c.u16();
            const std::uint8_t imageFlags = c.u8();
            std::vector<core::ColorBgra> table = global;
            if (imageFlags & 0x80) {
                table = readColorTable(c, 2 << (imageFlags & 7));
            }
            if (table.empty()) {
                // Without a color table: grayscale as a substitute
                for (int i = 0; i < 256; ++i) {
                    table.push_back({std::uint8_t(i), std::uint8_t(i), std::uint8_t(i), 255});
                }
            }
            const int minCode = c.u8();
            const Bytes compressed = c.subBlocks();
            const int canvasW = std::max(screenW, left + w);
            const int canvasH = std::max(screenH, top + h);
            checkImageSize(canvasW, canvasH);
            const std::vector<std::uint8_t> indices = lzwDecode(compressed, minCode, std::size_t(w) * std::size_t(h));

            // Row order when interlaced: 0,8,16…; 4,12…; 2,6…; 1,3…
            std::vector<int> rowOrder;
            rowOrder.reserve(std::size_t(h));
            if (imageFlags & 0x40) {
                for (int pass = 0; pass < 4; ++pass) {
                    static constexpr int kStart[4] = {0, 4, 2, 1};
                    static constexpr int kStep[4] = {8, 8, 4, 2};
                    for (int y = kStart[pass]; y < h; y += kStep[pass]) {
                        rowOrder.push_back(y);
                    }
                }
            } else {
                for (int y = 0; y < h; ++y) {
                    rowOrder.push_back(y);
                }
            }
            std::vector<core::ColorBgra> pixels(std::size_t(canvasW) * std::size_t(canvasH), core::ColorBgra{0, 0, 0, 0});
            for (int i = 0; i < h; ++i) {
                const int y = top + rowOrder[std::size_t(i)];
                for (int x = 0; x < w; ++x) {
                    const int idx = indices[std::size_t(i) * std::size_t(w) + std::size_t(x)];
                    if (idx == transparent || idx >= int(table.size())) {
                        continue;
                    }
                    pixels[std::size_t(y) * std::size_t(canvasW) + std::size_t(left + x)] = table[std::size_t(idx)];
                }
            }
            return documentFromPixels({canvasW, canvasH}, pixels.data(), 96, 96);
        }
    }

    Bytes save(const core::Document& document, const PropertyValues& options) const override {
        const PropertyValues v = resolvedOptions(options);
        const std::vector<core::ColorBgra> pixels = core::flatten(document);
        const core::Size size = document.size();
        if (size.width > 0xFFFF || size.height > 0xFFFF) {
            throw FormatError("The image is too large for the GIF format.");
        }
        const core::IndexedImage img =
            core::quantize(pixels.data(), size.width, size.height, saveopt::quantizeOptions(v, 256, true));
        int bits = 1;
        while ((1 << bits) < int(img.palette.size())) {
            ++bits;
        }
        Bytes out;
        const char* sig = "GIF89a";
        out.insert(out.end(), sig, sig + 6);
        putU16(out, std::uint16_t(size.width));
        putU16(out, std::uint16_t(size.height));
        out.push_back(std::uint8_t(0x80 | ((bits - 1) << 4) | (bits - 1))); // global table
        out.push_back(0);
        out.push_back(0);
        for (int i = 0; i < (1 << bits); ++i) {
            const core::ColorBgra c = i < int(img.palette.size()) ? img.palette[std::size_t(i)] : core::ColorBgra::black();
            out.push_back(c.r);
            out.push_back(c.g);
            out.push_back(c.b);
        }
        if (img.transparentIndex >= 0) {
            const std::uint8_t gce[] = {0x21, 0xF9, 4, 1, 0, 0, std::uint8_t(img.transparentIndex), 0};
            out.insert(out.end(), gce, gce + sizeof gce);
        }
        out.push_back(0x2C);
        putU16(out, 0);
        putU16(out, 0);
        putU16(out, std::uint16_t(size.width));
        putU16(out, std::uint16_t(size.height));
        out.push_back(0);
        const int minCode = std::max(2, bits);
        out.push_back(std::uint8_t(minCode));
        const Bytes lzw = lzwEncode(img.indices, minCode);
        for (std::size_t pos = 0; pos < lzw.size(); pos += 255) {
            const std::size_t n = std::min<std::size_t>(255, lzw.size() - pos);
            out.push_back(std::uint8_t(n));
            out.insert(out.end(), lzw.begin() + std::ptrdiff_t(pos), lzw.begin() + std::ptrdiff_t(pos + n));
        }
        out.push_back(0);
        out.push_back(0x3B);
        return out;
    }
};

} // namespace

std::unique_ptr<FileType> createGifFileType() { return std::make_unique<GifFileType>(); }

} // namespace zen::io
