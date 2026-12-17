// SPDX-License-Identifier: GPL-3.0-or-later
#include <zen/tools/ZoomLevels.h>

#include <array>

namespace zen::tools {

namespace {

constexpr std::array<double, 28> kPresets = {
    0.01, 0.02, 0.03, 0.04, 0.05, 0.06, 0.08, 0.12, 0.16, 0.25, 0.33, 0.50, 0.66, 1.00,
    1.50, 2.00, 3.00, 4.00, 5.00, 6.00, 8.00, 10.0, 12.0, 14.0, 16.0, 20.0, 24.0, 32.0,
};

constexpr double kEpsilon = 1e-6;

} // namespace

std::span<const double> zoomPresets() { return kPresets; }

double nextZoomIn(double scale) {
    for (double p : kPresets) {
        if (p > scale + kEpsilon) {
            return p;
        }
    }
    return kMaxZoom;
}

double nextZoomOut(double scale) {
    for (auto it = kPresets.rbegin(); it != kPresets.rend(); ++it) {
        if (*it < scale - kEpsilon) {
            return *it;
        }
    }
    return kMinZoom;
}

} // namespace zen::tools
