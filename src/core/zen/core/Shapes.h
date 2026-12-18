// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// Shape catalog (TOOL-19-S). Order, groups and names as in the original 5.2; the exact
// geometry (roundings, tip ratios, arrow dimensions) is reconstructed ⚠︎.

#include <zen/core/Geometry.h>

#include <cstdint>
#include <string_view>
#include <vector>

namespace zen::core {

enum class ShapeKind : std::uint8_t {
    // Basic Shapes
    Rectangle,
    RoundedRectangle,
    Ellipse,
    Diamond,
    Trapezoid,
    Parallelogram,
    Triangle,
    RightTriangle,
    // Polygons and Stars
    Pentagon,
    Hexagon,
    Heptagon,
    Octagon,
    Star3,
    Star4,
    Star5,
    Star6,
    // Arrows
    Arrow,
    NotchedArrow,
    DirectionArrow,
    ChevronArrow,
    // Callouts
    RectangleCallout,
    RoundedRectangleCallout,
    EllipseCallout,
    CloudCallout,
    // Symbols
    Lightning,
    CheckMark,
    Multiply,
    Gear,
    Heart,
};
inline constexpr int kShapeKindCount = 29;

struct ShapeGroup {
    std::string_view name;
    ShapeKind first;
    int count;
};

/// Groups in menu order.
[[nodiscard]] const std::vector<ShapeGroup>& shapeGroups();
[[nodiscard]] std::string_view shapeName(ShapeKind kind);

/// Outline of the shape in `box` as closed polygons (curves already flattened). Holes are
/// oriented in the opposite direction (nonzero rule). Result for fill and outline.
[[nodiscard]] std::vector<std::vector<PointF>> shapeOutline(ShapeKind kind, PointF topLeft, PointF bottomRight);

enum class ShapeDrawType : std::uint8_t {
    Outline,         ///< "Draw Shape Outline"
    Filled,          ///< "Draw Filled Shape"
    FilledOutline,   ///< "Draw Filled Shape With Outline"
};

} // namespace zen::core
