// SPDX-License-Identifier: GPL-3.0-or-later
#include <zen/core/Stroke.h>

#include <algorithm>
#include <cmath>
#include <numbers>

namespace zen::core {

namespace {

PointF lerp(PointF a, PointF b, double t) { return {a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t}; }
double dist(PointF a, PointF b) { return std::hypot(b.x - a.x, b.y - a.y); }

int stepsFor(double length) { return std::clamp(int(length / 2.0), 8, 512); }

void appendCubic(std::vector<PointF>& out, PointF p0, PointF p1, PointF p2, PointF p3) {
    const int steps = stepsFor(dist(p0, p1) + dist(p1, p2) + dist(p2, p3));
    for (int i = 1; i <= steps; ++i) {
        const double t = double(i) / steps;
        const double u = 1 - t;
        const double a = u * u * u, b = 3 * u * u * t, c = 3 * u * t * t, d = t * t * t;
        out.push_back({a * p0.x + b * p1.x + c * p2.x + d * p3.x, a * p0.y + b * p1.y + c * p2.y + d * p3.y});
    }
}

/// Polygon for a straight piece with flat ends.
void addQuad(StrokeRasterizer& r, PointF a, PointF b, double half, bool aa) {
    const double len = dist(a, b);
    if (len < 1e-9) {
        return;
    }
    const double nx = -(b.y - a.y) / len * half;
    const double ny = (b.x - a.x) / len * half;
    r.addPolygon({{a.x + nx, a.y + ny}, {b.x + nx, b.y + ny}, {b.x - nx, b.y - ny}, {a.x - nx, a.y - ny}}, aa);
}

void addDisc(StrokeRasterizer& r, PointF c, double width, bool aa) {
    r.addSegment(c.x, c.y, c.x, c.y, BrushShape{width, 1.0, aa});
}

/// Piece of a polyline from arc length s0 to s1.
std::vector<PointF> slice(const std::vector<PointF>& line, const std::vector<double>& cum, double s0, double s1) {
    std::vector<PointF> out;
    for (std::size_t i = 0; i + 1 < line.size(); ++i) {
        const double a = cum[i];
        const double b = cum[i + 1];
        if (b < s0 || a > s1 || b - a <= 0) {
            continue;
        }
        const PointF p0 = lerp(line[i], line[i + 1], std::clamp((s0 - a) / (b - a), 0.0, 1.0));
        const PointF p1 = lerp(line[i], line[i + 1], std::clamp((s1 - a) / (b - a), 0.0, 1.0));
        if (out.empty()) {
            out.push_back(p0);
        }
        out.push_back(p1);
    }
    return out;
}

void strokeSolid(StrokeRasterizer& r, const std::vector<PointF>& line, double width, bool aa) {
    const double half = width / 2.0;
    for (std::size_t i = 0; i + 1 < line.size(); ++i) {
        addQuad(r, line[i], line[i + 1], half, aa);
        if (i + 2 < line.size()) {
            addDisc(r, line[i + 1], width, aa); // round join
        }
    }
}

/// Draws the end at `tip` (direction from `from` to `tip`). Returns how far before the tip the
/// line should end so it does not stick out past the tip.
double capLength(LineCap cap, double width) {
    switch (cap) {
    case LineCap::Arrow:
    case LineCap::FilledArrow:
        return std::max(3.0 * width, 6.0) * 0.5;
    default:
        return 0;
    }
}

void drawCap(StrokeRasterizer& r, LineCap cap, PointF from, PointF tip, double width, bool aa) {
    const double len = dist(from, tip);
    if (len < 1e-9) {
        return;
    }
    const double ux = (tip.x - from.x) / len;
    const double uy = (tip.y - from.y) / len;
    const double headLength = std::max(3.0 * width, 6.0);
    const double headHalf = std::max(1.5 * width, 3.0);
    const PointF base{tip.x - ux * headLength, tip.y - uy * headLength};
    const PointF left{base.x - uy * headHalf, base.y + ux * headHalf};
    const PointF right{base.x + uy * headHalf, base.y - ux * headHalf};
    switch (cap) {
    case LineCap::Round:
        addDisc(r, tip, width, aa);
        break;
    case LineCap::Arrow:
        addQuad(r, left, tip, width / 2.0, aa);
        addQuad(r, right, tip, width / 2.0, aa);
        addDisc(r, tip, width, aa);
        break;
    case LineCap::FilledArrow:
        r.addPolygon({tip, left, right}, aa);
        break;
    case LineCap::Flat:
        break;
    }
}

} // namespace

std::vector<PointF> flattenCurve(CurveType type, const std::vector<PointF>& p) {
    if (p.size() < 2) {
        return p;
    }
    std::vector<PointF> out{p.front()};
    switch (type) {
    case CurveType::Straight:
        return p;
    case CurveType::Bezier:
        if (p.size() == 4) {
            appendCubic(out, p[0], p[1], p[2], p[3]);
            return out;
        }
        return p;
    case CurveType::Spline:
        // Catmull-Rom through all points (tension 0.5), ends duplicated ⚠︎
        for (std::size_t i = 0; i + 1 < p.size(); ++i) {
            const PointF p0 = p[i == 0 ? 0 : i - 1];
            const PointF p1 = p[i];
            const PointF p2 = p[i + 1];
            const PointF p3 = p[std::min(i + 2, p.size() - 1)];
            const PointF c1{p1.x + (p2.x - p0.x) / 6.0, p1.y + (p2.y - p0.y) / 6.0};
            const PointF c2{p2.x - (p3.x - p1.x) / 6.0, p2.y - (p3.y - p1.y) / 6.0};
            appendCubic(out, p1, c1, c2, p2);
        }
        return out;
    }
    return p;
}

std::vector<double> dashPattern(DashStyle style) {
    switch (style) {
    case DashStyle::Dash:
        return {3, 1};
    case DashStyle::Dot:
        return {1, 1};
    case DashStyle::DashDot:
        return {3, 1, 1, 1};
    case DashStyle::DashDotDot:
        return {3, 1, 1, 1, 1, 1};
    case DashStyle::Solid:
        break;
    }
    return {};
}

void strokePolyline(StrokeRasterizer& r, const std::vector<PointF>& input, const StrokeStyle& style) {
    std::vector<PointF> line;
    for (const PointF& pt : input) { // remove duplicate points
        if (line.empty() || dist(line.back(), pt) > 1e-9) {
            line.push_back(pt);
        }
    }
    const double width = std::max(1.0, style.width);
    if (line.size() < 2) {
        if (!line.empty()) {
            addDisc(r, line.front(), width, style.antialias);
        }
        return;
    }
    std::vector<double> cum(line.size(), 0.0);
    for (std::size_t i = 1; i < line.size(); ++i) {
        cum[i] = cum[i - 1] + dist(line[i - 1], line[i]);
    }
    const double total = cum.back();
    // With arrows the line ends at the arrow base.
    const double s0 = std::min(capLength(style.startCap, width), total / 2);
    const double s1 = std::max(total - capLength(style.endCap, width), total / 2);
    const std::vector<double> pattern = dashPattern(style.dash);
    if (pattern.empty()) {
        strokeSolid(r, slice(line, cum, s0, s1), width, style.antialias);
    } else {
        double s = s0;
        std::size_t k = 0;
        while (s < s1) {
            const double len = pattern[k % pattern.size()] * width;
            if (k % 2 == 0) {
                strokeSolid(r, slice(line, cum, s, std::min(s + len, s1)), width, style.antialias);
            }
            s += len;
            ++k;
        }
    }
    // Determine the direction at the ends from some distance away (more stable for curves).
    const double probe = std::min(total, std::max(2.0, width));
    const PointF startDir = slice(line, cum, 0, probe).back();
    const PointF endDir = slice(line, cum, total - probe, total).front();
    drawCap(r, style.startCap, startDir, line.front(), width, style.antialias);
    drawCap(r, style.endCap, endDir, line.back(), width, style.antialias);
}

} // namespace zen::core
