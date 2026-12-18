// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// Lines and curves (TOOL-18, outlines of the shapes TOOL-19): curve types, dash patterns and
// line ends as observed in the original 5.2; arrowhead dimensions and dash lengths
// reconstructed ⚠︎.

#include <zen/core/Raster.h>

#include <vector>

namespace zen::core {

enum class CurveType : std::uint8_t {
    Straight, ///< "Straight": polyline through the points
    Spline,   ///< "Spline (polyline)": smooth curve through all points
    Bezier,   ///< "Bézier": inner points are control points
};

enum class LineCap : std::uint8_t { Flat, Arrow, FilledArrow, Round };
enum class DashStyle : std::uint8_t { Solid, Dash, Dot, DashDot, DashDotDot };

struct StrokeStyle {
    double width = 2;
    LineCap startCap = LineCap::Flat;
    LineCap endCap = LineCap::Flat;
    DashStyle dash = DashStyle::Solid;
    bool antialias = true;
};

/// Curve as a polyline (fine enough for smooth display).
[[nodiscard]] std::vector<PointF> flattenCurve(CurveType type, const std::vector<PointF>& points);

/// Dash pattern in multiples of the line width: on, off, on, off, …
[[nodiscard]] std::vector<double> dashPattern(DashStyle style);

/// Draws a polyline as a line with width, pattern and ends.
void strokePolyline(StrokeRasterizer& raster, const std::vector<PointF>& polyline, const StrokeStyle& style);

} // namespace zen::core
