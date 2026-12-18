// SPDX-License-Identifier: GPL-3.0-or-later
#include <zen/core/Quantize.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <limits>
#include <unordered_map>

namespace zen::core {

namespace {

std::uint32_t rgbKey(ColorBgra c) { return (std::uint32_t(c.r) << 16) | (std::uint32_t(c.g) << 8) | c.b; }
ColorBgra fromKey(std::uint32_t k) {
    return {std::uint8_t(k & 0xFF), std::uint8_t((k >> 8) & 0xFF), std::uint8_t((k >> 16) & 0xFF), 255};
}

struct Entry {
    std::uint32_t key;
    std::uint32_t count;
};

// --- Octree ---------------------------------------------------------------------------------

class Octree {
public:
    explicit Octree(std::size_t reserve) { m_nodes.reserve(reserve); m_nodes.push_back({}); }

    void insert(std::uint32_t key, std::uint32_t count) {
        const int r = int(key >> 16) & 0xFF, g = int(key >> 8) & 0xFF, b = int(key) & 0xFF;
        int node = 0;
        for (int level = 0; level < 8; ++level) {
            const int shift = 7 - level;
            const int child = (((r >> shift) & 1) << 2) | (((g >> shift) & 1) << 1) | ((b >> shift) & 1);
            int next = m_nodes[std::size_t(node)].children[std::size_t(child)];
            if (next < 0) {
                next = int(m_nodes.size());
                m_nodes.push_back({});
                m_nodes.back().level = level + 1;
                m_nodes[std::size_t(node)].children[std::size_t(child)] = next;
                if (level + 1 < 8) {
                    m_reducible[std::size_t(level + 1)].push_back(next);
                } else {
                    ++m_leaves;
                }
                if (m_nodes[std::size_t(node)].childCount++ == 0 && node == 0) {
                    m_reducible[0].push_back(0);
                }
            }
            node = next;
        }
        Node& leaf = m_nodes[std::size_t(node)];
        leaf.leaf = true;
        leaf.r += std::uint64_t(r) * count;
        leaf.g += std::uint64_t(g) * count;
        leaf.b += std::uint64_t(b) * count;
        leaf.count += count;
    }

    std::vector<ColorBgra> palette(int maxColors) {
        // Merge leaves until the color count fits: deepest level first, there the
        // node with the fewest pixels.
        while (m_leaves > maxColors) {
            int level = 7;
            while (level >= 0 && m_reducible[std::size_t(level)].empty()) {
                --level;
            }
            if (level < 0) {
                break;
            }
            auto& list = m_reducible[std::size_t(level)];
            std::size_t best = 0;
            std::uint64_t bestCount = std::numeric_limits<std::uint64_t>::max();
            for (std::size_t i = 0; i < list.size(); ++i) {
                const std::uint64_t c = subtreeCount(list[i]);
                if (c < bestCount) {
                    bestCount = c;
                    best = i;
                }
            }
            const int nodeIndex = list[best];
            list[best] = list.back();
            list.pop_back();
            Node& n = m_nodes[std::size_t(nodeIndex)];
            if (n.leaf) {
                continue;
            }
            int merged = 0;
            for (int& c : n.children) {
                if (c < 0) {
                    continue;
                }
                collapse(c, n);
                c = -1;
                ++merged;
            }
            n.leaf = true;
            m_leaves -= merged - 1;
        }
        std::vector<ColorBgra> out;
        collect(0, out);
        return out;
    }

private:
    struct Node {
        std::array<int, 8> children{-1, -1, -1, -1, -1, -1, -1, -1};
        std::uint64_t r = 0, g = 0, b = 0, count = 0;
        int level = 0;
        int childCount = 0;
        bool leaf = false;
    };

    std::uint64_t subtreeCount(int index) const {
        const Node& n = m_nodes[std::size_t(index)];
        std::uint64_t c = n.count;
        if (!n.leaf) {
            for (int ch : n.children) {
                if (ch >= 0) {
                    c += subtreeCount(ch);
                }
            }
        }
        return c;
    }

    // Merge the child (always a leaf, because deeper levels are reduced first) into `into`
    void collapse(int index, Node& into) {
        const Node& n = m_nodes[std::size_t(index)];
        into.r += n.r;
        into.g += n.g;
        into.b += n.b;
        into.count += n.count;
    }

    void collect(int index, std::vector<ColorBgra>& out) const {
        const Node& n = m_nodes[std::size_t(index)];
        if (n.leaf && n.count > 0) {
            out.push_back({std::uint8_t((n.b + n.count / 2) / n.count), std::uint8_t((n.g + n.count / 2) / n.count),
                           std::uint8_t((n.r + n.count / 2) / n.count), 255});
            return;
        }
        for (int c : n.children) {
            if (c >= 0) {
                collect(c, out);
            }
        }
    }

    std::vector<Node> m_nodes;
    std::array<std::vector<int>, 8> m_reducible;
    int m_leaves = 0;
};

// --- Median cut ----------------------------------------------------------------------------

std::vector<ColorBgra> medianCut(std::vector<Entry> colors, int maxColors) {
    struct Box {
        std::size_t begin, end;
    };
    auto channel = [](std::uint32_t k, int ch) { return int(k >> (16 - 8 * ch)) & 0xFF; };
    auto extent = [&](const Box& b, int& widest) {
        int lo[3] = {255, 255, 255}, hi[3] = {0, 0, 0};
        for (std::size_t i = b.begin; i < b.end; ++i) {
            for (int ch = 0; ch < 3; ++ch) {
                const int v = channel(colors[i].key, ch);
                lo[ch] = std::min(lo[ch], v);
                hi[ch] = std::max(hi[ch], v);
            }
        }
        widest = 0;
        int best = -1;
        for (int ch = 0; ch < 3; ++ch) {
            if (hi[ch] - lo[ch] > best) {
                best = hi[ch] - lo[ch];
                widest = ch;
            }
        }
        return best;
    };
    std::vector<Box> boxes{{0, colors.size()}};
    while (int(boxes.size()) < maxColors) {
        // Split the box with the largest extent × pixel count
        std::size_t pick = boxes.size();
        double bestScore = 0;
        int pickChannel = 0;
        for (std::size_t i = 0; i < boxes.size(); ++i) {
            if (boxes[i].end - boxes[i].begin < 2) {
                continue;
            }
            int ch = 0;
            const int range = extent(boxes[i], ch);
            std::uint64_t pixels = 0;
            for (std::size_t k = boxes[i].begin; k < boxes[i].end; ++k) {
                pixels += colors[k].count;
            }
            const double score = double(range) * std::sqrt(double(pixels));
            if (range > 0 && score > bestScore) {
                bestScore = score;
                pick = i;
                pickChannel = ch;
            }
        }
        if (pick == boxes.size()) {
            break;
        }
        Box box = boxes[pick];
        std::sort(colors.begin() + std::ptrdiff_t(box.begin), colors.begin() + std::ptrdiff_t(box.end),
                  [&](const Entry& a, const Entry& b) { return channel(a.key, pickChannel) < channel(b.key, pickChannel); });
        std::uint64_t total = 0;
        for (std::size_t k = box.begin; k < box.end; ++k) {
            total += colors[k].count;
        }
        std::uint64_t acc = 0;
        std::size_t split = box.begin + 1;
        for (std::size_t k = box.begin; k < box.end - 1; ++k) {
            acc += colors[k].count;
            split = k + 1;
            if (acc * 2 >= total) {
                break;
            }
        }
        boxes[pick] = {box.begin, split};
        boxes.push_back({split, box.end});
    }
    std::vector<ColorBgra> palette;
    for (const Box& b : boxes) {
        std::uint64_t r = 0, g = 0, bl = 0, n = 0;
        for (std::size_t k = b.begin; k < b.end; ++k) {
            r += std::uint64_t(channel(colors[k].key, 0)) * colors[k].count;
            g += std::uint64_t(channel(colors[k].key, 1)) * colors[k].count;
            bl += std::uint64_t(channel(colors[k].key, 2)) * colors[k].count;
            n += colors[k].count;
        }
        if (n > 0) {
            palette.push_back({std::uint8_t((bl + n / 2) / n), std::uint8_t((g + n / 2) / n),
                               std::uint8_t((r + n / 2) / n), 255});
        }
    }
    return palette;
}

class NearestCache {
public:
    explicit NearestCache(const std::vector<ColorBgra>& palette, int skip) : m_palette(palette), m_skip(skip) {}

    std::uint8_t find(int r, int g, int b) {
        const std::uint32_t key = (std::uint32_t(r) << 16) | (std::uint32_t(g) << 8) | std::uint32_t(b);
        const auto it = m_cache.find(key);
        if (it != m_cache.end()) {
            return it->second;
        }
        int best = 0;
        int bestDist = std::numeric_limits<int>::max();
        for (int i = 0; i < int(m_palette.size()); ++i) {
            if (i == m_skip) {
                continue;
            }
            const ColorBgra& p = m_palette[std::size_t(i)];
            const int dr = p.r - r, dg = p.g - g, db = p.b - b;
            // weighted by perception (red 2, green 4, blue 3)
            const int d = 2 * dr * dr + 4 * dg * dg + 3 * db * db;
            if (d < bestDist) {
                bestDist = d;
                best = i;
            }
        }
        m_cache.emplace(key, std::uint8_t(best));
        return std::uint8_t(best);
    }

private:
    const std::vector<ColorBgra>& m_palette;
    int m_skip;
    std::unordered_map<std::uint32_t, std::uint8_t> m_cache;
};

} // namespace

IndexedImage quantize(const ColorBgra* pixels, int width, int height, const QuantizeOptions& options) {
    IndexedImage out;
    out.width = width;
    out.height = height;
    const std::size_t count = std::size_t(width) * std::size_t(height);
    out.indices.assign(count, 0);
    const int maxColors = std::clamp(options.maxColors, 2, 256);
    auto transparent = [&](const ColorBgra& c) { return options.allowTransparency && c.a < options.alphaThreshold; };

    // Histogram of the opaque colors
    std::unordered_map<std::uint32_t, std::uint32_t> histogram;
    bool anyTransparent = false;
    for (std::size_t i = 0; i < count; ++i) {
        if (transparent(pixels[i])) {
            anyTransparent = true;
            continue;
        }
        ++histogram[rgbKey(pixels[i])];
    }
    const int capacity = maxColors - (anyTransparent ? 1 : 0);
    std::vector<Entry> entries;
    entries.reserve(histogram.size());
    for (const auto& [k, n] : histogram) {
        entries.push_back({k, n});
    }
    std::sort(entries.begin(), entries.end(), [](const Entry& a, const Entry& b) { return a.key < b.key; });

    bool exact = int(entries.size()) <= capacity;
    if (exact) {
        for (const Entry& e : entries) {
            out.palette.push_back(fromKey(e.key));
        }
    } else if (options.method == QuantizeMethod::MedianCut) {
        out.palette = medianCut(entries, capacity);
    } else {
        Octree tree(entries.size() / 2 + 16);
        for (const Entry& e : entries) {
            tree.insert(e.key, e.count);
        }
        out.palette = tree.palette(capacity);
    }
    if (out.palette.empty()) {
        out.palette.push_back(ColorBgra::black());
    }
    if (anyTransparent) {
        out.transparentIndex = int(out.palette.size());
        out.palette.push_back({0, 0, 0, 0});
    }

    if (exact) {
        std::unordered_map<std::uint32_t, std::uint8_t> lookup;
        for (std::size_t i = 0; i < entries.size(); ++i) {
            lookup.emplace(entries[i].key, std::uint8_t(i));
        }
        for (std::size_t i = 0; i < count; ++i) {
            out.indices[i] = transparent(pixels[i]) ? std::uint8_t(out.transparentIndex) : lookup[rgbKey(pixels[i])];
        }
        return out;
    }

    NearestCache nearest(out.palette, out.transparentIndex);
    const float strength = float(std::clamp(options.ditherLevel, 0, 8)) / 8.0f;
    std::vector<float> errCur(std::size_t(width + 2) * 3, 0.0f), errNext(std::size_t(width + 2) * 3, 0.0f);
    for (int y = 0; y < height; ++y) {
        std::fill(errNext.begin(), errNext.end(), 0.0f);
        for (int x = 0; x < width; ++x) {
            const std::size_t i = std::size_t(y) * std::size_t(width) + std::size_t(x);
            const ColorBgra c = pixels[i];
            if (transparent(c)) {
                out.indices[i] = std::uint8_t(out.transparentIndex);
                continue;
            }
            float* e = &errCur[std::size_t(x + 1) * 3];
            const int r = std::clamp(int(std::lround(c.r + e[0])), 0, 255);
            const int g = std::clamp(int(std::lround(c.g + e[1])), 0, 255);
            const int b = std::clamp(int(std::lround(c.b + e[2])), 0, 255);
            const std::uint8_t idx = nearest.find(r, g, b);
            out.indices[i] = idx;
            if (strength <= 0.0f) {
                continue;
            }
            const ColorBgra& p = out.palette[idx];
            const float er = float(r - p.r) * strength, eg = float(g - p.g) * strength, eb = float(b - p.b) * strength;
            auto spread = [](float* t, float r0, float g0, float b0, float w) {
                t[0] += r0 * w;
                t[1] += g0 * w;
                t[2] += b0 * w;
            };
            spread(&errCur[std::size_t(x + 2) * 3], er, eg, eb, 7.0f / 16);
            spread(&errNext[std::size_t(x) * 3], er, eg, eb, 3.0f / 16);
            spread(&errNext[std::size_t(x + 1) * 3], er, eg, eb, 5.0f / 16);
            spread(&errNext[std::size_t(x + 2) * 3], er, eg, eb, 1.0f / 16);
        }
        std::swap(errCur, errNext);
    }
    return out;
}

int autoBitDepth(const ColorBgra* pixels, std::size_t count, bool allowIndexed) {
    bool partialAlpha = false;
    bool anyTransparent = false;
    std::unordered_map<std::uint32_t, bool> colors;
    bool many = !allowIndexed;
    for (std::size_t i = 0; i < count; ++i) {
        const ColorBgra c = pixels[i];
        if (c.a != 255) {
            anyTransparent = true;
            if (c.a != 0) {
                partialAlpha = true;
            }
        }
        if (!many && c.a != 0) {
            colors.emplace(rgbKey(c), true);
            if (colors.size() + (anyTransparent ? 1 : 0) > 256) {
                many = true;
            }
        }
    }
    if (!many && !partialAlpha && colors.size() + (anyTransparent ? 1 : 0) <= 256) {
        return 8;
    }
    return anyTransparent ? 32 : 24;
}

} // namespace zen::core
