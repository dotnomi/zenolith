// SPDX-License-Identifier: GPL-3.0-or-later
#include <zen/core/Clipboard.h>

#include <zen/core/Compositor.h>
#include <zen/core/SelectionOperations.h>

#include <algorithm>
#include <cstring>
#include <limits>

namespace zen::core {

std::optional<CopiedPixels> copyPixels(const Document& document, bool merged) {
    const Selection& selection = document.selection();
    const Rect area = selection.isEmpty() ? document.bounds() : selection.bounds().intersected(document.bounds());
    if (area.isEmpty()) {
        return std::nullopt;
    }
    CopiedPixels out{ImageBuffer(area.size()), {area.x, area.y}};
    if (merged) {
        compositeRect(document, area, out.image.pixels.data(), area.width);
    } else {
        document.layer(document.activeLayerIndex()).surface.readRect(area, out.image.pixels.data(), area.width);
    }
    if (!selection.isEmpty() && !selection.isRectangle()) {
        for (int y = 0; y < area.height; ++y) {
            ColorBgra* row = out.image.row(y);
            for (int x = 0; x < area.width; ++x) {
                if (!selection.contains(area.x + x, area.y + y)) {
                    row[x] = ColorBgra::transparent();
                }
            }
        }
    }
    return out;
}

bool cutPixels(Document& document) {
    if (!document.selection().isEmpty()) {
        return eraseSelection(document, "Cut", "cut");
    }
    // Without a selection: the whole layer; the (empty) selection stays unchanged.
    const Selection none = document.selection();
    document.setSelection(Selection::all(document.size()));
    const bool done = eraseSelection(document, "Cut", "cut");
    document.setSelection(none);
    return done;
}

namespace {

constexpr char kMagic[7] = {'Z', 'E', 'N', 'S', 'E', 'L', '1'};

void putInt(std::vector<std::uint8_t>& out, std::int32_t v) {
    const auto u = static_cast<std::uint32_t>(v);
    for (int i = 0; i < 4; ++i) {
        out.push_back(static_cast<std::uint8_t>(u >> (8 * i)));
    }
}

bool getInt(const std::vector<std::uint8_t>& in, std::size_t& pos, std::int32_t& v) {
    if (pos + 4 > in.size()) {
        return false;
    }
    std::uint32_t u = 0;
    for (int i = 0; i < 4; ++i) {
        u |= std::uint32_t(in[pos + std::size_t(i)]) << (8 * i);
    }
    pos += 4;
    v = static_cast<std::int32_t>(u);
    return true;
}

} // namespace

std::vector<std::uint8_t> serializeSelection(const Selection& selection) {
    std::vector<std::uint8_t> out(std::begin(kMagic), std::end(kMagic));
    const Rect b = selection.bounds();
    putInt(out, b.y);
    putInt(out, selection.isEmpty() ? 0 : b.height);
    for (int y = b.top(); !selection.isEmpty() && y < b.bottom(); ++y) {
        const auto& spans = selection.row(y);
        putInt(out, std::int32_t(spans.size()));
        for (const Span& s : spans) {
            putInt(out, s.x0);
            putInt(out, s.x1);
        }
    }
    return out;
}

std::optional<Selection> deserializeSelection(const std::vector<std::uint8_t>& bytes) {
    if (bytes.size() < sizeof kMagic || std::memcmp(bytes.data(), kMagic, sizeof kMagic) != 0) {
        return std::nullopt;
    }
    std::size_t pos = sizeof kMagic;
    std::int32_t top = 0;
    std::int32_t count = 0;
    if (!getInt(bytes, pos, top) || !getInt(bytes, pos, count) || count < 0 ||
        std::size_t(count) > (bytes.size() - pos) / 4) {
        return std::nullopt;
    }
    std::vector<std::vector<Span>> rows(static_cast<std::size_t>(count));
    for (auto& row : rows) {
        std::int32_t n = 0;
        if (!getInt(bytes, pos, n) || n < 0 || std::size_t(n) > (bytes.size() - pos) / 8) {
            return std::nullopt;
        }
        int last = std::numeric_limits<int>::min();
        for (int i = 0; i < n; ++i) {
            std::int32_t x0 = 0;
            std::int32_t x1 = 0;
            getInt(bytes, pos, x0);
            getInt(bytes, pos, x1);
            if (x1 <= x0 || x0 < last) { // invalid: empty, unsorted or overlapping
                return std::nullopt;
            }
            last = x1;
            row.push_back({x0, x1});
        }
    }
    // Trim empty rows at the edges (fromSpans expects none).
    std::size_t first = 0;
    while (first < rows.size() && rows[first].empty()) {
        ++first;
    }
    std::size_t end = rows.size();
    while (end > first && rows[end - 1].empty()) {
        --end;
    }
    if (first == end) {
        return Selection{};
    }
    std::vector<std::vector<Span>> trimmed(std::make_move_iterator(rows.begin() + std::ptrdiff_t(first)),
                                           std::make_move_iterator(rows.begin() + std::ptrdiff_t(end)));
    return Selection::fromSpans(top + int(first), std::move(trimmed));
}

bool pasteSelection(Document& document, const Selection& pasted, SelectionMode mode) {
    Selection result = document.selection().combined(pasted, mode);
    return changeSelection(document, std::move(result), "Paste Selection", "paste");
}

std::unique_ptr<Document> documentFromImage(const ImageBuffer& image) {
    auto doc = Document::createBlank(image.size, ColorBgra::transparent());
    doc->layer(0).surface.writeRect(Rect::fromSize(image.size), image.pixels.data(), image.width());
    return doc;
}

Point pastePosition(Size canvas, Size image, Point preferred) {
    auto axis = [](int canvasLen, int imageLen, int want) {
        want = std::max(0, want);
        if (want + imageLen > canvasLen) {
            want = std::max(0, canvasLen - imageLen);
        }
        return want;
    };
    return {axis(canvas.width, image.width, preferred.x), axis(canvas.height, image.height, preferred.y)};
}

} // namespace zen::core
