// SPDX-License-Identifier: GPL-3.0-or-later
#include <zen/io/Bcn.h>

#include <zen/io/Bc7Tables.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <span>

namespace zen::io::bcn {

namespace {

// --- Helpers ---------------------------------------------------------------------------------

std::uint16_t le16(const std::uint8_t* p) { return std::uint16_t(p[0] | (p[1] << 8)); }
void putLe16(std::uint8_t* p, std::uint16_t v) {
    p[0] = std::uint8_t(v & 0xFF);
    p[1] = std::uint8_t(v >> 8);
}

struct Rgb {
    int r, g, b;
};

Rgb expand565(std::uint16_t c) {
    const int r = (c >> 11) & 31, g = (c >> 5) & 63, b = c & 31;
    return {(r << 3) | (r >> 2), (g << 2) | (g >> 4), (b << 3) | (b >> 2)};
}

std::uint16_t pack565(double r, double g, double b) {
    const int r5 = std::clamp(int(std::lround(r * 31.0 / 255.0)), 0, 31);
    const int g6 = std::clamp(int(std::lround(g * 63.0 / 255.0)), 0, 63);
    const int b5 = std::clamp(int(std::lround(b * 31.0 / 255.0)), 0, 31);
    return std::uint16_t((r5 << 11) | (g6 << 5) | b5);
}

/// Decode the color part of BC1/2/3. fourColor: BC2/BC3 always use four colors.
void decodeColor(const std::uint8_t* src, Block& out, bool fourColor, bool allowTransparent) {
    const std::uint16_t c0 = le16(src), c1 = le16(src + 2);
    const Rgb a = expand565(c0), b = expand565(c1);
    std::array<core::ColorBgra, 4> pal;
    pal[0] = {std::uint8_t(a.b), std::uint8_t(a.g), std::uint8_t(a.r), 255};
    pal[1] = {std::uint8_t(b.b), std::uint8_t(b.g), std::uint8_t(b.r), 255};
    if (fourColor || c0 > c1) {
        pal[2] = {std::uint8_t((2 * a.b + b.b) / 3), std::uint8_t((2 * a.g + b.g) / 3), std::uint8_t((2 * a.r + b.r) / 3), 255};
        pal[3] = {std::uint8_t((a.b + 2 * b.b) / 3), std::uint8_t((a.g + 2 * b.g) / 3), std::uint8_t((a.r + 2 * b.r) / 3), 255};
    } else {
        pal[2] = {std::uint8_t((a.b + b.b) / 2), std::uint8_t((a.g + b.g) / 2), std::uint8_t((a.r + b.r) / 2), 255};
        pal[3] = allowTransparent ? core::ColorBgra{0, 0, 0, 0} : core::ColorBgra{0, 0, 0, 255};
    }
    std::uint32_t bits = std::uint32_t(src[4]) | (std::uint32_t(src[5]) << 8) | (std::uint32_t(src[6]) << 16) |
                         (std::uint32_t(src[7]) << 24);
    for (int i = 0; i < 16; ++i) {
        out[std::size_t(i)] = pal[bits & 3];
        bits >>= 2;
    }
}

// --- BC1 encoding ---------------------------------------------------------------------------

struct Weights {
    double r, g, b;
};

Weights weightsFor(bool perceptual) {
    // Perceptual: Rec. 709 luminance weights ⚠︎ (how strongly the original weights is unknown)
    return perceptual ? Weights{0.2126 * 3, 0.7152 * 3, 0.0722 * 3} : Weights{1, 1, 1};
}

double colorDistance(const Weights& w, double r0, double g0, double b0, double r1, double g1, double b1) {
    const double dr = r0 - r1, dg = g0 - g1, db = b0 - b1;
    return w.r * dr * dr + w.g * dg * dg + w.b * db * db;
}

/// Principal axis of the (weighted) color cloud via power iteration.
void principalAxis(const double (*px)[3], int n, const Weights& w, double mean[3], double axis[3]) {
    const double sw[3] = {std::sqrt(w.r), std::sqrt(w.g), std::sqrt(w.b)};
    mean[0] = mean[1] = mean[2] = 0;
    for (int i = 0; i < n; ++i) {
        for (int c = 0; c < 3; ++c) {
            mean[c] += px[i][c];
        }
    }
    for (double& m : std::span(mean, 3)) {
        m /= std::max(1, n);
    }
    double cov[6] = {0, 0, 0, 0, 0, 0};
    for (int i = 0; i < n; ++i) {
        const double d[3] = {(px[i][0] - mean[0]) * sw[0], (px[i][1] - mean[1]) * sw[1], (px[i][2] - mean[2]) * sw[2]};
        cov[0] += d[0] * d[0];
        cov[1] += d[0] * d[1];
        cov[2] += d[0] * d[2];
        cov[3] += d[1] * d[1];
        cov[4] += d[1] * d[2];
        cov[5] += d[2] * d[2];
    }
    double v[3] = {1, 1, 1};
    for (int it = 0; it < 8; ++it) {
        const double x = cov[0] * v[0] + cov[1] * v[1] + cov[2] * v[2];
        const double y = cov[1] * v[0] + cov[3] * v[1] + cov[4] * v[2];
        const double z = cov[2] * v[0] + cov[4] * v[1] + cov[5] * v[2];
        const double len = std::sqrt(x * x + y * y + z * z);
        if (len < 1e-12) {
            break;
        }
        v[0] = x / len;
        v[1] = y / len;
        v[2] = z / len;
    }
    // back to unweighted space
    axis[0] = v[0] / sw[0];
    axis[1] = v[1] / sw[1];
    axis[2] = v[2] / sw[2];
}

/// Choose indices into a palette, optionally with error diffusion. Returns the total error.
double chooseIndices(const double (*px)[3], const bool* skip, const std::array<Rgb, 4>& pal, int count,
                     const Weights& w, bool dither, std::array<std::uint8_t, 16>& idx) {
    double err[16][3] = {};
    double total = 0;
    for (int i = 0; i < 16; ++i) {
        if (skip[i]) {
            continue;
        }
        double c[3] = {px[i][0], px[i][1], px[i][2]};
        if (dither) {
            for (int k = 0; k < 3; ++k) {
                c[k] = std::clamp(c[k] + err[i][k], 0.0, 255.0);
            }
        }
        int best = 0;
        double bestD = std::numeric_limits<double>::max();
        for (int p = 0; p < count; ++p) {
            const double d = colorDistance(w, c[0], c[1], c[2], pal[std::size_t(p)].r, pal[std::size_t(p)].g, pal[std::size_t(p)].b);
            if (d < bestD) {
                bestD = d;
                best = p;
            }
        }
        idx[std::size_t(i)] = std::uint8_t(best);
        total += colorDistance(w, px[i][0], px[i][1], px[i][2], pal[std::size_t(best)].r, pal[std::size_t(best)].g,
                               pal[std::size_t(best)].b);
        if (dither) {
            const double e[3] = {c[0] - pal[std::size_t(best)].r, c[1] - pal[std::size_t(best)].g,
                                 c[2] - pal[std::size_t(best)].b};
            const int x = i % 4, y = i / 4;
            auto spread = [&](int dx, int dy, double f) {
                const int nx = x + dx, ny = y + dy;
                if (nx >= 0 && nx < 4 && ny < 4) {
                    for (int k = 0; k < 3; ++k) {
                        err[ny * 4 + nx][k] += e[k] * f;
                    }
                }
            };
            spread(1, 0, 7.0 / 16);
            spread(-1, 1, 3.0 / 16);
            spread(0, 1, 5.0 / 16);
            spread(1, 1, 1.0 / 16);
        }
    }
    return total;
}

std::array<Rgb, 4> palette(std::uint16_t c0, std::uint16_t c1, bool threeColor) {
    const Rgb a = expand565(c0), b = expand565(c1);
    if (threeColor) {
        return {a, b, Rgb{(a.r + b.r) / 2, (a.g + b.g) / 2, (a.b + b.b) / 2}, Rgb{0, 0, 0}};
    }
    return {a, b, Rgb{(2 * a.r + b.r) / 3, (2 * a.g + b.g) / 3, (2 * a.b + b.b) / 3},
            Rgb{(a.r + 2 * b.r) / 3, (a.g + 2 * b.g) / 3, (a.b + 2 * b.b) / 3}};
}

void encodeColor(const Block& in, std::uint8_t* dst, const EncodeOptions& o, bool allowTransparent) {
    const Weights w = weightsFor(o.perceptual);
    double px[16][3];
    bool transparent[16];
    bool anyTransparent = false;
    int n = 0;
    double opaque[16][3];
    for (int i = 0; i < 16; ++i) {
        const core::ColorBgra c = in[std::size_t(i)];
        px[i][0] = c.r;
        px[i][1] = c.g;
        px[i][2] = c.b;
        transparent[i] = allowTransparent && c.a < 128;
        anyTransparent = anyTransparent || transparent[i];
        if (!transparent[i]) {
            opaque[n][0] = c.r;
            opaque[n][1] = c.g;
            opaque[n][2] = c.b;
            ++n;
        }
    }
    std::array<std::uint8_t, 16> idx{};
    std::uint16_t c0 = 0, c1 = 0;
    if (n == 0) {
        // fully transparent: three-color mode, all index 3
        putLe16(dst, 0);
        putLe16(dst + 2, 0);
        dst[4] = dst[5] = dst[6] = dst[7] = 0xFF;
        return;
    }
    double mean[3], axis[3];
    principalAxis(opaque, n, w, mean, axis);
    double lo = std::numeric_limits<double>::max(), hi = -lo;
    for (int i = 0; i < n; ++i) {
        const double t = (opaque[i][0] - mean[0]) * axis[0] + (opaque[i][1] - mean[1]) * axis[1] +
                         (opaque[i][2] - mean[2]) * axis[2];
        lo = std::min(lo, t);
        hi = std::max(hi, t);
    }
    const double inset = (hi - lo) / 16.0;
    lo += inset;
    hi -= inset;
    auto at = [&](double t, int c) { return std::clamp(mean[c] + axis[c] * t, 0.0, 255.0); };
    c0 = pack565(at(hi, 0), at(hi, 1), at(hi, 2));
    c1 = pack565(at(lo, 0), at(lo, 1), at(lo, 2));

    const bool three = anyTransparent;
    auto evaluate = [&](std::uint16_t a, std::uint16_t b, std::array<std::uint8_t, 16>& ix) {
        if (three && a > b) {
            std::swap(a, b);
        } else if (!three && a < b) {
            std::swap(a, b);
        }
        const auto pal = palette(a, b, three || a == b);
        const double e = chooseIndices(px, transparent, pal, three || a == b ? 3 : 4, w, o.dither, ix);
        return std::pair<double, std::pair<std::uint16_t, std::uint16_t>>{e, {a, b}};
    };
    auto best = evaluate(c0, c1, idx);
    // Refine: recompute the endpoints from the indices via least squares
    for (int iter = 0; iter < (o.effort > 0 ? 2 : 0); ++iter) {
        const bool threeMode = three || best.second.first == best.second.second;
        double aa = 0, bb = 0, ab = 0, ax[3] = {0, 0, 0}, bx[3] = {0, 0, 0};
        for (int i = 0; i < 16; ++i) {
            if (transparent[i]) {
                continue;
            }
            const int k = idx[std::size_t(i)];
            double t = 0; // weight of endpoint 1
            if (threeMode) {
                t = k == 0 ? 0 : (k == 1 ? 1 : 0.5);
            } else {
                static constexpr double kT[4] = {0, 1, 1.0 / 3, 2.0 / 3};
                t = kT[k];
            }
            const double s = 1 - t;
            aa += s * s;
            bb += t * t;
            ab += s * t;
            for (int c = 0; c < 3; ++c) {
                ax[c] += s * px[i][c];
                bx[c] += t * px[i][c];
            }
        }
        const double det = aa * bb - ab * ab;
        if (std::abs(det) < 1e-9) {
            break;
        }
        double e0[3], e1[3];
        for (int c = 0; c < 3; ++c) {
            e0[c] = std::clamp((ax[c] * bb - bx[c] * ab) / det, 0.0, 255.0);
            e1[c] = std::clamp((bx[c] * aa - ax[c] * ab) / det, 0.0, 255.0);
        }
        std::array<std::uint8_t, 16> trial{};
        const auto candidate = evaluate(pack565(e0[0], e0[1], e0[2]), pack565(e1[0], e1[1], e1[2]), trial);
        if (candidate.first < best.first) {
            best = candidate;
            idx = trial;
        } else {
            break;
        }
    }
    c0 = best.second.first;
    c1 = best.second.second;
    putLe16(dst, c0);
    putLe16(dst + 2, c1);
    std::uint32_t bits = 0;
    for (int i = 15; i >= 0; --i) {
        const std::uint32_t k = transparent[i] ? 3u : idx[std::size_t(i)];
        bits = (bits << 2) | k;
    }
    dst[4] = std::uint8_t(bits);
    dst[5] = std::uint8_t(bits >> 8);
    dst[6] = std::uint8_t(bits >> 16);
    dst[7] = std::uint8_t(bits >> 24);
}

// --- BC4 -------------------------------------------------------------------------------------

std::array<int, 8> bc4Palette(int a0, int a1, bool isSigned) {
    std::array<int, 8> p{a0, a1, 0, 0, 0, 0, 0, 0};
    if (a0 > a1) {
        for (int i = 1; i <= 6; ++i) {
            p[std::size_t(i + 1)] = ((7 - i) * a0 + i * a1) / 7;
        }
    } else {
        for (int i = 1; i <= 4; ++i) {
            p[std::size_t(i + 1)] = ((5 - i) * a0 + i * a1) / 5;
        }
        p[6] = isSigned ? -127 : 0;
        p[7] = isSigned ? 127 : 255;
    }
    return p;
}

// --- BC7 -------------------------------------------------------------------------------------

class BitReader {
public:
    explicit BitReader(const std::uint8_t* p) {
        std::memcpy(&m_lo, p, 8);
        std::memcpy(&m_hi, p + 8, 8);
    }
    std::uint32_t get(int n) {
        std::uint32_t v = 0;
        for (int i = 0; i < n; ++i, ++m_pos) {
            const std::uint64_t word = m_pos < 64 ? m_lo : m_hi;
            v |= std::uint32_t((word >> (m_pos & 63)) & 1u) << i;
        }
        return v;
    }

private:
    std::uint64_t m_lo = 0, m_hi = 0;
    int m_pos = 0;
};

class BitWriter {
public:
    void put(std::uint32_t v, int n) {
        for (int i = 0; i < n; ++i, ++m_pos) {
            if ((v >> i) & 1u) {
                (m_pos < 64 ? m_lo : m_hi) |= std::uint64_t(1) << (m_pos & 63);
            }
        }
    }
    void store(std::uint8_t* dst) const {
        std::memcpy(dst, &m_lo, 8);
        std::memcpy(dst + 8, &m_hi, 8);
    }

private:
    std::uint64_t m_lo = 0, m_hi = 0;
    int m_pos = 0;
};

struct ModeInfo {
    int subsets, partitionBits, rotationBits, indexSelectionBits, colorBits, alphaBits, endpointPBits, sharedPBits,
        indexBits, indexBits2;
};

constexpr ModeInfo kModes[8] = {
    {3, 4, 0, 0, 4, 0, 1, 0, 3, 0}, {2, 6, 0, 0, 6, 0, 0, 1, 3, 0}, {3, 6, 0, 0, 5, 0, 0, 0, 2, 0},
    {2, 6, 0, 0, 7, 0, 1, 0, 2, 0}, {1, 0, 2, 1, 5, 6, 0, 0, 2, 3}, {1, 0, 2, 0, 7, 8, 0, 0, 2, 2},
    {1, 0, 0, 0, 7, 7, 1, 0, 4, 0}, {2, 6, 0, 0, 5, 5, 1, 0, 2, 0},
};

constexpr int kWeights2[4] = {0, 21, 43, 64};
constexpr int kWeights3[8] = {0, 9, 18, 27, 37, 46, 55, 64};
constexpr int kWeights4[16] = {0, 4, 9, 13, 17, 21, 26, 30, 34, 38, 43, 47, 51, 55, 60, 64};

const int* weightTable(int bits) { return bits == 2 ? kWeights2 : (bits == 3 ? kWeights3 : kWeights4); }

int interpolate(int a, int b, int weight) { return ((64 - weight) * a + weight * b + 32) >> 6; }

int subsetOf(int subsets, int partition, int pixel) {
    if (subsets == 2) {
        return (kPartition2[std::size_t(partition)] >> pixel) & 1;
    }
    if (subsets == 3) {
        return int((kPartition3[std::size_t(partition)] >> (2 * pixel)) & 3u);
    }
    return 0;
}

bool isAnchor(int subsets, int partition, int pixel) {
    if (pixel == 0) {
        return true;
    }
    if (subsets == 2) {
        return pixel == kAnchor2[std::size_t(partition)];
    }
    if (subsets == 3) {
        return pixel == kAnchor3[std::size_t(partition)][0] || pixel == kAnchor3[std::size_t(partition)][1];
    }
    return false;
}

} // namespace

// --- Public functions ------------------------------------------------------------------------

void decodeBc1(const std::uint8_t* src, Block& out, bool allowTransparent) { decodeColor(src, out, false, allowTransparent); }

void decodeBc2(const std::uint8_t* src, Block& out) {
    decodeColor(src + 8, out, true, false);
    for (int i = 0; i < 16; ++i) {
        const int a = (src[i / 2] >> ((i & 1) * 4)) & 0xF;
        out[std::size_t(i)].a = std::uint8_t(a * 17);
    }
}

void decodeBc3(const std::uint8_t* src, Block& out) {
    decodeColor(src + 8, out, true, false);
    Channel alpha;
    decodeBc4(src, alpha, false);
    for (int i = 0; i < 16; ++i) {
        out[std::size_t(i)].a = alpha[std::size_t(i)];
    }
}

void decodeBc4(const std::uint8_t* src, Channel& out, bool isSigned) {
    int a0 = src[0], a1 = src[1];
    if (isSigned) {
        a0 = std::max(-127, int(std::int8_t(src[0])));
        a1 = std::max(-127, int(std::int8_t(src[1])));
    }
    const auto pal = bc4Palette(a0, a1, isSigned);
    std::uint64_t bits = 0;
    for (int i = 0; i < 6; ++i) {
        bits |= std::uint64_t(src[2 + i]) << (8 * i);
    }
    for (int i = 0; i < 16; ++i) {
        const int v = pal[std::size_t((bits >> (3 * i)) & 7u)];
        out[std::size_t(i)] = isSigned ? std::uint8_t(std::clamp(int(std::lround((v + 127) * 255.0 / 254.0)), 0, 255))
                                       : std::uint8_t(v);
    }
}

void decodeBc7(const std::uint8_t* src, Block& out) {
    int mode = 0;
    while (mode < 8 && ((src[0] >> mode) & 1) == 0) {
        ++mode;
    }
    if (mode >= 8) {
        out.fill({0, 0, 0, 0});
        return;
    }
    const ModeInfo& m = kModes[mode];
    BitReader r(src);
    r.get(mode + 1);
    const int partition = int(r.get(m.partitionBits));
    const int rotation = int(r.get(m.rotationBits));
    const int indexSelection = int(r.get(m.indexSelectionBits));
    const int endpoints = m.subsets * 2;
    int ep[6][4] = {};
    for (int c = 0; c < 3; ++c) {
        for (int e = 0; e < endpoints; ++e) {
            ep[e][c] = int(r.get(m.colorBits));
        }
    }
    for (int e = 0; e < endpoints; ++e) {
        ep[e][3] = m.alphaBits > 0 ? int(r.get(m.alphaBits)) : 255;
    }
    int colorBits = m.colorBits;
    int alphaBits = m.alphaBits;
    if (m.endpointPBits || m.sharedPBits) {
        int pbits[6] = {};
        if (m.endpointPBits) {
            for (int e = 0; e < endpoints; ++e) {
                pbits[e] = int(r.get(1));
            }
        } else {
            for (int s = 0; s < m.subsets; ++s) {
                pbits[2 * s] = pbits[2 * s + 1] = int(r.get(1));
            }
        }
        for (int e = 0; e < endpoints; ++e) {
            for (int c = 0; c < 3; ++c) {
                ep[e][c] = (ep[e][c] << 1) | pbits[e];
            }
            if (m.alphaBits > 0) {
                ep[e][3] = (ep[e][3] << 1) | pbits[e];
            }
        }
        ++colorBits;
        if (alphaBits > 0) {
            ++alphaBits;
        }
    }
    auto expand = [](int v, int bits) { return bits >= 8 ? v : ((v << (8 - bits)) | (v >> (2 * bits - 8))); };
    for (int e = 0; e < endpoints; ++e) {
        for (int c = 0; c < 3; ++c) {
            ep[e][c] = expand(ep[e][c], colorBits);
        }
        if (m.alphaBits > 0) {
            ep[e][3] = expand(ep[e][3], alphaBits);
        }
    }
    int idx[16] = {}, idx2[16] = {};
    for (int i = 0; i < 16; ++i) {
        idx[i] = int(r.get(isAnchor(m.subsets, partition, i) ? m.indexBits - 1 : m.indexBits));
    }
    if (m.indexBits2 > 0) {
        for (int i = 0; i < 16; ++i) {
            idx2[i] = int(r.get(i == 0 ? m.indexBits2 - 1 : m.indexBits2));
        }
    }
    for (int i = 0; i < 16; ++i) {
        const int s = subsetOf(m.subsets, partition, i);
        const int* e0 = ep[2 * s];
        const int* e1 = ep[2 * s + 1];
        int colorIndex = idx[i], alphaIndex = idx[i];
        int colorIndexBits = m.indexBits, alphaIndexBits = m.indexBits;
        if (m.indexBits2 > 0) {
            if (indexSelection) {
                colorIndex = idx2[i];
                colorIndexBits = m.indexBits2;
            } else {
                alphaIndex = idx2[i];
                alphaIndexBits = m.indexBits2;
            }
        }
        const int cw = weightTable(colorIndexBits)[colorIndex];
        const int aw = weightTable(alphaIndexBits)[alphaIndex];
        int px[4] = {interpolate(e0[0], e1[0], cw), interpolate(e0[1], e1[1], cw), interpolate(e0[2], e1[2], cw),
                     interpolate(e0[3], e1[3], aw)};
        if (rotation > 0) {
            std::swap(px[3], px[rotation - 1]);
        }
        out[std::size_t(i)] = {std::uint8_t(px[2]), std::uint8_t(px[1]), std::uint8_t(px[0]), std::uint8_t(px[3])};
    }
}

void encodeBc1(const Block& in, std::uint8_t* dst, const EncodeOptions& options, bool allowTransparent) {
    encodeColor(in, dst, options, allowTransparent);
}

void encodeBc2(const Block& in, std::uint8_t* dst, const EncodeOptions& options) {
    for (int i = 0; i < 8; ++i) {
        const int lo = (in[std::size_t(2 * i)].a * 15 + 127) / 255;
        const int hi = (in[std::size_t(2 * i + 1)].a * 15 + 127) / 255;
        dst[i] = std::uint8_t(lo | (hi << 4));
    }
    Block opaque = in;
    for (auto& c : opaque) {
        c.a = 255;
    }
    encodeColor(opaque, dst + 8, options, false);
}

void encodeBc3(const Block& in, std::uint8_t* dst, const EncodeOptions& options) {
    Channel alpha;
    for (int i = 0; i < 16; ++i) {
        alpha[std::size_t(i)] = in[std::size_t(i)].a;
    }
    encodeBc4(alpha, dst, false);
    Block opaque = in;
    for (auto& c : opaque) {
        c.a = 255;
    }
    encodeColor(opaque, dst + 8, options, false);
}

void encodeBc4(const Channel& in, std::uint8_t* dst, bool isSigned) {
    int v[16];
    for (int i = 0; i < 16; ++i) {
        v[i] = isSigned ? std::clamp(int(std::lround(in[std::size_t(i)] * 254.0 / 255.0)) - 127, -127, 127)
                        : int(in[std::size_t(i)]);
    }
    const int lo = *std::min_element(v, v + 16);
    const int hi = *std::max_element(v, v + 16);
    auto encodeWith = [&](int a0, int a1, std::uint64_t& bits) {
        const auto pal = bc4Palette(a0, a1, isSigned);
        long err = 0;
        bits = 0;
        for (int i = 0; i < 16; ++i) {
            int best = 0;
            int bestD = std::numeric_limits<int>::max();
            for (int p = 0; p < 8; ++p) {
                const int d = std::abs(pal[std::size_t(p)] - v[i]);
                if (d < bestD) {
                    bestD = d;
                    best = p;
                }
            }
            err += long(bestD) * bestD;
            bits |= std::uint64_t(best) << (3 * i);
        }
        return err;
    };
    std::uint64_t bits8 = 0, bits6 = 0;
    // Eight-value mode (a0 > a1) and six-value mode with fixed extremes (a0 ≤ a1)
    const long err8 = hi > lo ? encodeWith(hi, lo, bits8) : std::numeric_limits<long>::max();
    int lo6 = std::numeric_limits<int>::max(), hi6 = std::numeric_limits<int>::min();
    const int minV = isSigned ? -127 : 0, maxV = isSigned ? 127 : 255;
    for (int x : v) {
        if (x != minV && x != maxV) {
            lo6 = std::min(lo6, x);
            hi6 = std::max(hi6, x);
        }
    }
    if (lo6 > hi6) {
        lo6 = hi6 = lo;
    }
    const long err6 = encodeWith(lo6, hi6, bits6);
    const bool useEight = err8 < err6;
    const int a0 = useEight ? hi : lo6;
    const int a1 = useEight ? lo : hi6;
    dst[0] = std::uint8_t(a0 & 0xFF);
    dst[1] = std::uint8_t(a1 & 0xFF);
    const std::uint64_t bits = useEight ? bits8 : bits6;
    for (int i = 0; i < 6; ++i) {
        dst[2 + i] = std::uint8_t(bits >> (8 * i));
    }
}

void encodeBc7(const Block& in, std::uint8_t* dst, const EncodeOptions& options) {
    // Weights per channel (R, G, B, A)
    const Weights w = weightsFor(options.perceptual);
    const double cw[4] = {w.r, w.g, w.b, 1.0};
    double px[16][4];
    double mean[4] = {0, 0, 0, 0};
    for (int i = 0; i < 16; ++i) {
        const core::ColorBgra c = in[std::size_t(i)];
        px[i][0] = c.r;
        px[i][1] = c.g;
        px[i][2] = c.b;
        px[i][3] = c.a;
        for (int k = 0; k < 4; ++k) {
            mean[k] += px[i][k] / 16.0;
        }
    }
    // Principal axis in RGBA
    double cov[4][4] = {};
    for (int i = 0; i < 16; ++i) {
        for (int a = 0; a < 4; ++a) {
            for (int b = 0; b < 4; ++b) {
                cov[a][b] += (px[i][a] - mean[a]) * (px[i][b] - mean[b]) * std::sqrt(cw[a] * cw[b]);
            }
        }
    }
    double axis[4] = {1, 1, 1, 1};
    for (int it = 0; it < 10; ++it) {
        double next[4] = {0, 0, 0, 0};
        for (int a = 0; a < 4; ++a) {
            for (int b = 0; b < 4; ++b) {
                next[a] += cov[a][b] * axis[b];
            }
        }
        const double len = std::sqrt(next[0] * next[0] + next[1] * next[1] + next[2] * next[2] + next[3] * next[3]);
        if (len < 1e-12) {
            break;
        }
        for (int a = 0; a < 4; ++a) {
            axis[a] = next[a] / len;
        }
    }
    for (int a = 0; a < 4; ++a) {
        axis[a] /= std::sqrt(cw[a]);
    }
    double lo = std::numeric_limits<double>::max(), hi = -lo;
    for (int i = 0; i < 16; ++i) {
        double t = 0;
        for (int a = 0; a < 4; ++a) {
            t += (px[i][a] - mean[a]) * axis[a];
        }
        lo = std::min(lo, t);
        hi = std::max(hi, t);
    }
    double e0[4], e1[4];
    for (int a = 0; a < 4; ++a) {
        e0[a] = std::clamp(mean[a] + axis[a] * lo, 0.0, 255.0);
        e1[a] = std::clamp(mean[a] + axis[a] * hi, 0.0, 255.0);
    }

    struct Result {
        double error = std::numeric_limits<double>::max();
        int q[2][4] = {};
        int p[2] = {};
        int idx[16] = {};
    };
    auto evaluate = [&](const double* a, const double* b) {
        Result best;
        for (int pb = 0; pb < 4; ++pb) {
            Result r;
            r.p[0] = pb & 1;
            r.p[1] = pb >> 1;
            int v[2][4];
            for (int k = 0; k < 4; ++k) {
                r.q[0][k] = std::clamp(int(std::lround((a[k] - r.p[0]) / 2.0)), 0, 127);
                r.q[1][k] = std::clamp(int(std::lround((b[k] - r.p[1]) / 2.0)), 0, 127);
                v[0][k] = (r.q[0][k] << 1) | r.p[0];
                v[1][k] = (r.q[1][k] << 1) | r.p[1];
            }
            int pal[16][4];
            for (int j = 0; j < 16; ++j) {
                for (int k = 0; k < 4; ++k) {
                    pal[j][k] = interpolate(v[0][k], v[1][k], kWeights4[j]);
                }
            }
            r.error = 0;
            for (int i = 0; i < 16; ++i) {
                double bestD = std::numeric_limits<double>::max();
                for (int j = 0; j < 16; ++j) {
                    double d = 0;
                    for (int k = 0; k < 4; ++k) {
                        const double diff = px[i][k] - pal[j][k];
                        d += cw[k] * diff * diff;
                    }
                    if (d < bestD) {
                        bestD = d;
                        r.idx[i] = j;
                    }
                }
                r.error += bestD;
            }
            if (r.error < best.error) {
                best = r;
            }
        }
        return best;
    };
    Result best = evaluate(e0, e1);
    const int iterations = options.effort <= 0 ? 0 : (options.effort == 1 ? 2 : 6);
    for (int iter = 0; iter < iterations; ++iter) {
        // least squares for the endpoints from the chosen indices
        double aa = 0, bb = 0, ab = 0, ax[4] = {0, 0, 0, 0}, bx[4] = {0, 0, 0, 0};
        for (int i = 0; i < 16; ++i) {
            const double t = kWeights4[best.idx[i]] / 64.0, s = 1 - t;
            aa += s * s;
            bb += t * t;
            ab += s * t;
            for (int k = 0; k < 4; ++k) {
                ax[k] += s * px[i][k];
                bx[k] += t * px[i][k];
            }
        }
        const double det = aa * bb - ab * ab;
        if (std::abs(det) < 1e-9) {
            break;
        }
        double n0[4], n1[4];
        for (int k = 0; k < 4; ++k) {
            n0[k] = std::clamp((ax[k] * bb - bx[k] * ab) / det, 0.0, 255.0);
            n1[k] = std::clamp((bx[k] * aa - ax[k] * ab) / det, 0.0, 255.0);
        }
        const Result r = evaluate(n0, n1);
        if (r.error < best.error) {
            best = r;
        } else {
            break;
        }
    }
    // Anchor: the highest index bit of pixel 0 must be 0
    if (best.idx[0] & 8) {
        for (int k = 0; k < 4; ++k) {
            std::swap(best.q[0][k], best.q[1][k]);
        }
        std::swap(best.p[0], best.p[1]);
        for (int& i : best.idx) {
            i = 15 - i;
        }
    }
    BitWriter bw;
    bw.put(1u << 6, 7);
    for (int k = 0; k < 4; ++k) {
        bw.put(std::uint32_t(best.q[0][k]), 7);
        bw.put(std::uint32_t(best.q[1][k]), 7);
    }
    bw.put(std::uint32_t(best.p[0]), 1);
    bw.put(std::uint32_t(best.p[1]), 1);
    for (int i = 0; i < 16; ++i) {
        bw.put(std::uint32_t(best.idx[i]), i == 0 ? 3 : 4);
    }
    bw.store(dst);
}

} // namespace zen::io::bcn
