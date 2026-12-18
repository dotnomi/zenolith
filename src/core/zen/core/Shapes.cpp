// SPDX-License-Identifier: GPL-3.0-or-later
#include <zen/core/Shapes.h>

#include <algorithm>
#include <cmath>
#include <numbers>

namespace zen::core {

namespace {

using Poly = std::vector<PointF>;
constexpr double kPi = std::numbers::pi;

/// Elliptical arc around (cx, cy) from angle a0 to a1 (radians, y pointing down), without the end point.
void appendArc(Poly& out, double cx, double cy, double rx, double ry, double a0, double a1, int steps) {
    for (int i = 0; i < steps; ++i) {
        const double a = a0 + (a1 - a0) * i / steps;
        out.push_back({cx + rx * std::cos(a), cy + ry * std::sin(a)});
    }
}

Poly ellipse(double cx, double cy, double rx, double ry, bool reverse = false, int steps = 96) {
    Poly p;
    appendArc(p, cx, cy, rx, ry, reverse ? 2 * kPi : 0, reverse ? 0 : 2 * kPi, steps);
    return p;
}

Poly regular(int n, double innerRatio) {
    // Tip at the top; with innerRatio > 0 a star with 2n corners.
    Poly p;
    const int count = innerRatio > 0 ? 2 * n : n;
    for (int i = 0; i < count; ++i) {
        const double a = -kPi / 2 + 2 * kPi * i / count;
        const double r = (innerRatio > 0 && i % 2 == 1) ? 0.5 * innerRatio : 0.5;
        p.push_back({0.5 + r * std::cos(a), 0.5 + r * std::sin(a)});
    }
    return p;
}

void appendCubic(Poly& out, PointF p0, PointF p1, PointF p2, PointF p3, int steps = 24) {
    for (int i = 0; i < steps; ++i) {
        const double t = double(i) / steps;
        const double u = 1 - t;
        out.push_back({u * u * u * p0.x + 3 * u * u * t * p1.x + 3 * u * t * t * p2.x + t * t * t * p3.x,
                       u * u * u * p0.y + 3 * u * u * t * p1.y + 3 * u * t * t * p2.y + t * t * t * p3.y});
    }
}

/// Rounded rectangle in real coordinates (radius in pixels), clockwise from the top left.
/// `tail`: optional tip at the bottom left (callout), points in real coordinates.
Poly roundedRect(double x0, double y0, double x1, double y1, const Poly& tail) {
    const double r = std::min(20.0, 0.2 * std::min(std::abs(x1 - x0), std::abs(y1 - y0))); // ⚠︎ radius
    const int steps = 12;
    Poly p;
    appendArc(p, x0 + r, y0 + r, r, r, kPi, 1.5 * kPi, steps);
    appendArc(p, x1 - r, y0 + r, r, r, 1.5 * kPi, 2 * kPi, steps);
    appendArc(p, x1 - r, y1 - r, r, r, 0, 0.5 * kPi, steps);
    p.insert(p.end(), tail.begin(), tail.end()); // bottom edge runs from right to left
    appendArc(p, x0 + r, y1 - r, r, r, 0.5 * kPi, kPi, steps);
    return p;
}

PointF map(PointF unit, PointF tl, PointF br) {
    return {tl.x + (br.x - tl.x) * unit.x, tl.y + (br.y - tl.y) * unit.y};
}

std::vector<Poly> unitShape(ShapeKind kind) {
    switch (kind) {
    case ShapeKind::Rectangle:
        return {{{0, 0}, {1, 0}, {1, 1}, {0, 1}}};
    case ShapeKind::Ellipse:
        return {ellipse(0.5, 0.5, 0.5, 0.5)};
    case ShapeKind::Diamond:
        return {{{0.5, 0}, {1, 0.5}, {0.5, 1}, {0, 0.5}}};
    case ShapeKind::Trapezoid:
        return {{{0.2, 0}, {0.8, 0}, {1, 1}, {0, 1}}};
    case ShapeKind::Parallelogram:
        return {{{0.2, 0}, {1, 0}, {0.8, 1}, {0, 1}}};
    case ShapeKind::Triangle:
        return {{{0.5, 0}, {1, 1}, {0, 1}}};
    case ShapeKind::RightTriangle:
        return {{{0, 0}, {1, 1}, {0, 1}}};
    case ShapeKind::Pentagon:
        return {regular(5, 0)};
    case ShapeKind::Hexagon:
        return {regular(6, 0)};
    case ShapeKind::Heptagon:
        return {regular(7, 0)};
    case ShapeKind::Octagon:
        return {regular(8, 0)};
    case ShapeKind::Star3:
        return {regular(3, 0.25)};
    case ShapeKind::Star4:
        return {regular(4, 0.35)};
    case ShapeKind::Star5:
        return {regular(5, 0.382)};
    case ShapeKind::Star6:
        return {regular(6, 0.577)};
    case ShapeKind::Arrow:
        return {{{0, 0.3}, {0.6, 0.3}, {0.6, 0}, {1, 0.5}, {0.6, 1}, {0.6, 0.7}, {0, 0.7}}};
    case ShapeKind::NotchedArrow:
        return {{{0, 0.3}, {0.6, 0.3}, {0.6, 0}, {1, 0.5}, {0.6, 1}, {0.6, 0.7}, {0, 0.7}, {0.15, 0.5}}};
    case ShapeKind::DirectionArrow:
        return {{{0, 0}, {0.75, 0}, {1, 0.5}, {0.75, 1}, {0, 1}}};
    case ShapeKind::ChevronArrow:
        return {{{0, 0}, {0.75, 0}, {1, 0.5}, {0.75, 1}, {0, 1}, {0.25, 0.5}}};
    case ShapeKind::RectangleCallout:
        return {{{0, 0}, {1, 0}, {1, 0.75}, {0.35, 0.75}, {0.12, 1}, {0.18, 0.75}, {0, 0.75}}};
    case ShapeKind::EllipseCallout: {
        // Ellipse (upper part) with a tip toward the bottom left
        Poly p;
        const double a0 = kPi * 0.62; // base of the tip at the bottom left
        const double a1 = kPi * 0.78;
        appendArc(p, 0.5, 0.4, 0.5, 0.4, a1, a0 + 2 * kPi, 84);
        p.push_back({0.5 + 0.5 * std::cos(a0), 0.4 + 0.4 * std::sin(a0)});
        p.push_back({0.1, 1});
        return {p};
    }
    case ShapeKind::CloudCallout: {
        Poly body;
        for (int i = 0; i < 120; ++i) {
            const double a = 2 * kPi * i / 120;
            const double bump = 1 + 0.06 * std::abs(std::sin(5 * a)); // cloud bumps
            body.push_back({0.5 + 0.47 * bump * std::cos(a), 0.38 + 0.36 * bump * std::sin(a)});
        }
        return {body, ellipse(0.2, 0.85, 0.06, 0.05), ellipse(0.08, 0.96, 0.04, 0.035)};
    }
    case ShapeKind::Lightning:
        return {{{0.55, 0}, {0.15, 0.55}, {0.45, 0.55}, {0.3, 1}, {0.85, 0.4}, {0.55, 0.4}, {0.8, 0}}};
    case ShapeKind::CheckMark:
        return {{{0, 0.55}, {0.15, 0.4}, {0.38, 0.62}, {0.85, 0.1}, {1, 0.25}, {0.38, 0.9}}};
    case ShapeKind::Multiply:
        return {{{0.15, 0}, {0.5, 0.35}, {0.85, 0}, {1, 0.15}, {0.65, 0.5}, {1, 0.85}, {0.85, 1}, {0.5, 0.65},
                 {0.15, 1}, {0, 0.85}, {0.35, 0.5}, {0, 0.15}}};
    case ShapeKind::Gear: {
        Poly outer;
        const int teeth = 8;
        for (int t = 0; t < teeth; ++t) {
            const double base = 2 * kPi * t / teeth;
            const double w = 2 * kPi / teeth;
            // tooth root – flank – tooth tip – flank
            const double angles[4] = {base, base + w * 0.2, base + w * 0.5, base + w * 0.7};
            const double radii[4] = {0.36, 0.5, 0.5, 0.36};
            for (int k = 0; k < 4; ++k) {
                outer.push_back({0.5 + radii[k] * std::cos(angles[k]), 0.5 + radii[k] * std::sin(angles[k])});
            }
        }
        return {outer, ellipse(0.5, 0.5, 0.15, 0.15, true, 48)};
    }
    case ShapeKind::Heart: {
        Poly p;
        appendCubic(p, {0.5, 1}, {0.38, 0.86}, {0, 0.62}, {0, 0.3});
        appendCubic(p, {0, 0.3}, {0, 0.02}, {0.42, -0.02}, {0.5, 0.24});
        appendCubic(p, {0.5, 0.24}, {0.58, -0.02}, {1, 0.02}, {1, 0.3});
        appendCubic(p, {1, 0.3}, {1, 0.62}, {0.62, 0.86}, {0.5, 1});
        return {p};
    }
    case ShapeKind::RoundedRectangle:
    case ShapeKind::RoundedRectangleCallout:
        break; // in real coordinates, see shapeOutline
    }
    return {};
}

} // namespace

const std::vector<ShapeGroup>& shapeGroups() {
    static const std::vector<ShapeGroup> groups = {
        {"Basic Shapes", ShapeKind::Rectangle, 8},
        {"Polygons and Stars", ShapeKind::Pentagon, 8},
        {"Arrows", ShapeKind::Arrow, 4},
        {"Callouts", ShapeKind::RectangleCallout, 4},
        {"Symbols", ShapeKind::Lightning, 5},
    };
    return groups;
}

std::string_view shapeName(ShapeKind kind) {
    // Names as in the toolbar of the original 5.2
    static constexpr std::string_view names[kShapeKindCount] = {
        "Rectangle", "Rounded Rectangle", "Ellipse", "Diamond", "Trapezoid", "Parallelogram", "Triangle",
        "Right Triangle", "Pentagon", "Hexagon", "Heptagon", "Octagon", "3 Point Star",
        "4 Point Star", "5 Point Star", "6 Point Star", "Arrow", "Notched Arrow",
        "Direction Arrow", "Chevron Arrow", "Rectangle Callout", "Rounded Rectangle Callout",
        "Ellipse Callout", "Cloud Callout", "Lightning", "Check Mark", "Multiply", "Gear",
        "Heart"};
    const int i = int(kind);
    return i >= 0 && i < kShapeKindCount ? names[i] : names[0];
}

std::vector<std::vector<PointF>> shapeOutline(ShapeKind kind, PointF tl, PointF br) {
    const double x0 = std::min(tl.x, br.x), x1 = std::max(tl.x, br.x);
    const double y0 = std::min(tl.y, br.y), y1 = std::max(tl.y, br.y);
    if (kind == ShapeKind::RoundedRectangle) {
        return {roundedRect(x0, y0, x1, y1, {})};
    }
    if (kind == ShapeKind::RoundedRectangleCallout) {
        const double w = x1 - x0;
        const double body = y0 + (y1 - y0) * 0.75;
        return {roundedRect(x0, y0, x1, body, {{x0 + 0.35 * w, body}, {x0 + 0.12 * w, y1}, {x0 + 0.18 * w, body}})};
    }
    std::vector<Poly> polys = unitShape(kind);
    for (Poly& p : polys) {
        for (PointF& pt : p) {
            pt = map(pt, {x0, y0}, {x1, y1});
        }
    }
    return polys;
}

} // namespace zen::core
