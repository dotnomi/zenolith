// SPDX-License-Identifier: GPL-3.0-or-later
#include <zen/core/Resample.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>

namespace zen::core {

const char* resamplingModeName(ResamplingMode mode) {
    switch (mode) {
    case ResamplingMode::Bicubic: return "Bicubic";
    case ResamplingMode::BicubicSmooth: return "Bicubic (Smooth)";
    case ResamplingMode::Bilinear: return "Bilinear";
    case ResamplingMode::BilinearLowQuality: return "Bilinear (Low Quality)";
    case ResamplingMode::AdaptiveSharp: return "Adaptive (Sharp)";
    case ResamplingMode::Lanczos: return "Lanczos";
    case ResamplingMode::Fant: return "Fant";
    case ResamplingMode::NearestNeighbor: return "Nearest Neighbor";
    }
    return "Bicubic";
}

namespace {

struct Kernel {
    double support = 1; ///< radius at scale 1
    double (*fn)(double) = nullptr;
    bool areaScaled = true; ///< widen by the factor when downscaling
};

double box(double x) { return std::abs(x) <= 0.5 ? 1.0 : 0.0; }
double triangle(double x) {
    x = std::abs(x);
    return x < 1 ? 1 - x : 0;
}
double cubic(double x, double b, double c) {
    x = std::abs(x);
    if (x < 1) {
        return ((12 - 9 * b - 6 * c) * x * x * x + (-18 + 12 * b + 6 * c) * x * x + (6 - 2 * b)) / 6;
    }
    if (x < 2) {
        return ((-b - 6 * c) * x * x * x + (6 * b + 30 * c) * x * x + (-12 * b - 48 * c) * x + (8 * b + 24 * c)) / 6;
    }
    return 0;
}
double catmullRom(double x) { return cubic(x, 0, 0.5); }
double bspline(double x) { return cubic(x, 1, 0); }
double sinc(double x) {
    if (std::abs(x) < 1e-9) {
        return 1;
    }
    const double px = std::numbers::pi * x;
    return std::sin(px) / px;
}
double lanczos3(double x) { return std::abs(x) < 3 ? sinc(x) * sinc(x / 3) : 0; }
double lanczos2(double x) { return std::abs(x) < 2 ? sinc(x) * sinc(x / 2) : 0; }

Kernel kernelFor(ResamplingMode mode, bool downscale) {
    switch (mode) {
    case ResamplingMode::Bicubic: return {2, catmullRom};
    case ResamplingMode::BicubicSmooth: return {2, bspline};
    case ResamplingMode::Bilinear: return {1, triangle};
    case ResamplingMode::BilinearLowQuality: return {1, triangle, false};
    case ResamplingMode::AdaptiveSharp: return downscale ? Kernel{3, lanczos3} : Kernel{2, lanczos2};
    case ResamplingMode::Lanczos: return {3, lanczos3};
    case ResamplingMode::Fant: return {0.5, box};
    case ResamplingMode::NearestNeighbor: return {0.5, box, false};
    }
    return {2, catmullRom};
}

/// Weights for one axis: per target pixel the first source index and the weights.
struct Contributions {
    std::vector<int> first;
    std::vector<int> count;
    std::vector<float> weights;
    int stride = 0;
};

Contributions contributions(int srcLen, int dstLen, ResamplingMode mode) {
    const double scale = double(dstLen) / srcLen;
    const Kernel k = kernelFor(mode, scale < 1);
    const double widen = (k.areaScaled && scale < 1) ? 1 / scale : 1;
    const double support = std::max(0.5, k.support * widen);
    Contributions c;
    c.stride = int(std::ceil(support * 2)) + 2;
    c.first.resize(std::size_t(dstLen));
    c.count.resize(std::size_t(dstLen));
    c.weights.assign(std::size_t(dstLen) * std::size_t(c.stride), 0.f);
    for (int i = 0; i < dstLen; ++i) {
        const double center = (i + 0.5) / scale; // in source coordinates
        if (mode == ResamplingMode::NearestNeighbor) {
            c.first[std::size_t(i)] = std::clamp(int(std::floor(center)), 0, srcLen - 1);
            c.count[std::size_t(i)] = 1;
            c.weights[std::size_t(i) * std::size_t(c.stride)] = 1.f;
            continue;
        }
        int lo = int(std::floor(center - support));
        int hi = int(std::ceil(center + support));
        lo = std::max(lo, 0);
        hi = std::min(hi, srcLen - 1);
        double sum = 0;
        std::vector<double> w;
        for (int j = lo; j <= hi; ++j) {
            const double v = k.fn(((j + 0.5) - center) / widen);
            w.push_back(v);
            sum += v;
        }
        // Edge pixels: normalize the weights (equivalent to "repeat edge" for missing neighbors).
        if (std::abs(sum) < 1e-12) {
            lo = std::clamp(int(std::floor(center)), 0, srcLen - 1);
            w = {1.0};
            sum = 1;
        }
        const int n = std::min<int>(int(w.size()), c.stride);
        c.first[std::size_t(i)] = lo;
        c.count[std::size_t(i)] = n;
        for (int j = 0; j < n; ++j) {
            c.weights[std::size_t(i) * std::size_t(c.stride) + std::size_t(j)] = float(w[std::size_t(j)] / sum);
        }
    }
    return c;
}

std::array<float, 256> srgbToLinearTable() {
    std::array<float, 256> t{};
    for (int i = 0; i < 256; ++i) {
        const double c = i / 255.0;
        t[std::size_t(i)] = float(c <= 0.04045 ? c / 12.92 : std::pow((c + 0.055) / 1.055, 2.4));
    }
    return t;
}

/// linear → sRGB via a table with 4096 steps (pow per pixel would be too slow).
std::uint8_t linearToSrgb(float v) {
    static const auto table = [] {
        std::array<std::uint8_t, 4097> t{};
        for (int i = 0; i <= 4096; ++i) {
            const double l = i / 4096.0;
            const double c = l <= 0.0031308 ? l * 12.92 : 1.055 * std::pow(l, 1 / 2.4) - 0.055;
            t[std::size_t(i)] = static_cast<std::uint8_t>(std::lround(std::clamp(c, 0.0, 1.0) * 255));
        }
        return t;
    }();
    return table[std::size_t(std::lround(std::clamp(v, 0.f, 1.f) * 4096))];
}

} // namespace

ImageBuffer resample(const ImageBuffer& src, Size size, ResamplingMode mode, bool gammaCorrect) {
    if (size.isEmpty() || src.size.isEmpty()) {
        return ImageBuffer(size);
    }
    if (size == src.size) {
        return src;
    }
    static const std::array<float, 256> toLinear = srgbToLinearTable();
    const int sw = src.width();
    const int sh = src.height();
    const int dw = size.width;
    const int dh = size.height;

    // Premultiplied (and linear if requested) as floating point: 4 channels B, G, R, A.
    std::vector<float> in(std::size_t(sw) * std::size_t(sh) * 4);
    for (std::size_t i = 0; i < src.pixels.size(); ++i) {
        const ColorBgra p = src.pixels[i];
        const float a = p.a / 255.f;
        auto ch = [&](std::uint8_t v) { return (gammaCorrect ? toLinear[v] : v / 255.f) * a; };
        in[i * 4 + 0] = ch(p.b);
        in[i * 4 + 1] = ch(p.g);
        in[i * 4 + 2] = ch(p.r);
        in[i * 4 + 3] = a;
    }

    // First horizontally …
    const Contributions cx = contributions(sw, dw, mode);
    std::vector<float> mid(std::size_t(dw) * std::size_t(sh) * 4);
    for (int y = 0; y < sh; ++y) {
        const float* row = in.data() + std::size_t(y) * std::size_t(sw) * 4;
        float* out = mid.data() + std::size_t(y) * std::size_t(dw) * 4;
        for (int x = 0; x < dw; ++x) {
            const float* w = cx.weights.data() + std::size_t(x) * std::size_t(cx.stride);
            const int first = cx.first[std::size_t(x)];
            std::array<float, 4> acc{};
            for (int j = 0; j < cx.count[std::size_t(x)]; ++j) {
                const float* p = row + std::size_t(first + j) * 4;
                for (int c = 0; c < 4; ++c) {
                    acc[std::size_t(c)] += p[c] * w[j];
                }
            }
            std::copy(acc.begin(), acc.end(), out + std::size_t(x) * 4);
        }
    }
    // … then vertically.
    const Contributions cy = contributions(sh, dh, mode);
    ImageBuffer result(size);
    std::vector<float> acc(std::size_t(dw) * 4);
    for (int y = 0; y < dh; ++y) {
        std::fill(acc.begin(), acc.end(), 0.f);
        const float* w = cy.weights.data() + std::size_t(y) * std::size_t(cy.stride);
        const int first = cy.first[std::size_t(y)];
        for (int j = 0; j < cy.count[std::size_t(y)]; ++j) {
            const float* row = mid.data() + std::size_t(first + j) * std::size_t(dw) * 4;
            const float wj = w[j];
            for (std::size_t i = 0; i < acc.size(); ++i) {
                acc[i] += row[i] * wj;
            }
        }
        ColorBgra* out = result.row(y);
        for (int x = 0; x < dw; ++x) {
            const float* p = acc.data() + std::size_t(x) * 4;
            const float a = std::clamp(p[3], 0.f, 1.f);
            const auto alpha = static_cast<std::uint8_t>(std::lround(a * 255));
            if (alpha == 0) {
                out[x] = ColorBgra::transparent();
                continue;
            }
            auto ch = [&](float v) {
                const float c = std::clamp(v / a, 0.f, 1.f);
                return gammaCorrect ? linearToSrgb(c) : static_cast<std::uint8_t>(std::lround(c * 255));
            };
            out[x] = {ch(p[0]), ch(p[1]), ch(p[2]), alpha};
        }
    }
    return result;
}

} // namespace zen::core
