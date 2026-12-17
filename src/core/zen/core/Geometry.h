// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <algorithm>

namespace zen::core {

/// Size in whole pixels.
struct Size {
    int width = 0;
    int height = 0;

    [[nodiscard]] bool isEmpty() const { return width <= 0 || height <= 0; }
    friend bool operator==(const Size&, const Size&) = default;
};

struct Point {
    int x = 0;
    int y = 0;
    friend bool operator==(const Point&, const Point&) = default;
};

struct PointF {
    double x = 0;
    double y = 0;
    friend bool operator==(const PointF&, const PointF&) = default;
};

/// Axis-aligned rectangle; `right()`/`bottom()` are exclusive.
struct Rect {
    int x = 0;
    int y = 0;
    int width = 0;
    int height = 0;

    static Rect fromSize(Size s) { return {0, 0, s.width, s.height}; }

    [[nodiscard]] int left() const { return x; }
    [[nodiscard]] int top() const { return y; }
    [[nodiscard]] int right() const { return x + width; }
    [[nodiscard]] int bottom() const { return y + height; }
    [[nodiscard]] bool isEmpty() const { return width <= 0 || height <= 0; }
    [[nodiscard]] Size size() const { return {width, height}; }

    [[nodiscard]] bool contains(Point p) const { return p.x >= x && p.y >= y && p.x < right() && p.y < bottom(); }

    [[nodiscard]] Rect intersected(const Rect& o) const {
        const int l = std::max(x, o.x);
        const int t = std::max(y, o.y);
        const int r = std::min(right(), o.right());
        const int b = std::min(bottom(), o.bottom());
        if (r <= l || b <= t) {
            return {};
        }
        return {l, t, r - l, b - t};
    }

    [[nodiscard]] Rect united(const Rect& o) const {
        if (isEmpty()) {
            return o;
        }
        if (o.isEmpty()) {
            return *this;
        }
        const int l = std::min(x, o.x);
        const int t = std::min(y, o.y);
        return {l, t, std::max(right(), o.right()) - l, std::max(bottom(), o.bottom()) - t};
    }

    friend bool operator==(const Rect&, const Rect&) = default;
};

} // namespace zen::core
