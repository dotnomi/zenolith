// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <zen/core/Geometry.h>

#include <cstdint>
#include <memory>
#include <vector>

namespace zen::core {

/// How a new selection is combined with the existing one (OPT-01).
enum class SelectionMode : std::uint8_t {
    Replace,   ///< Replace
    Union,     ///< Union (Ctrl)
    Exclude,   ///< Exclude (right-click)
    Intersect, ///< Intersect (Alt)
    Xor,       ///< Invert (Ctrl + right-click)
};

/// A horizontal span [x0, x1) of a pixel row.
struct Span {
    int x0 = 0;
    int x1 = 0;
    friend bool operator==(const Span&, const Span&) = default;
};

/// Selection as a set of selected pixels, stored as sorted spans per row.
///
/// Immutable value with shared data: copies (history, preview while dragging) cost
/// nothing. An empty selection means "nothing selected" – then tools and
/// commands act on the whole image, as in the original.
///
/// DEVIATION ⚠︎: edges are pixel-exact without antialiasing; the original can rasterize selections
/// antialiased. The coordinates may lie outside the image (moved selection).
class Selection {
public:
    Selection() = default;

    [[nodiscard]] static Selection fromRect(const Rect& rect);
    /// Ellipse in the rectangle [x0, x1) × [y0, y1): pixels whose center lies inside.
    [[nodiscard]] static Selection fromEllipse(double x0, double y0, double x1, double y1);
    /// Polygon (Lasso), even-odd fill rule, pixel centers.
    [[nodiscard]] static Selection fromPolygon(const std::vector<PointF>& points);
    /// Mask (width × height, ≠ 0 = selected), e.g. from the Magic Wand.
    [[nodiscard]] static Selection fromMask(const std::vector<std::uint8_t>& mask, Size size);
    [[nodiscard]] static Selection all(Size size) { return fromRect(Rect::fromSize(size)); }
    /// Rows starting at `top`, spans per row sorted and non-overlapping.
    [[nodiscard]] static Selection fromSpans(int top, std::vector<std::vector<Span>> rows) {
        return fromRows(top, std::move(rows));
    }

    [[nodiscard]] bool isEmpty() const { return !m_data; }
    /// Bounding rectangle (empty if nothing is selected).
    [[nodiscard]] Rect bounds() const { return m_data ? m_data->bounds : Rect{}; }
    [[nodiscard]] bool contains(int x, int y) const;
    /// Spans of row y (empty outside).
    [[nodiscard]] const std::vector<Span>& row(int y) const;
    /// Is the selection exactly one rectangle?
    [[nodiscard]] bool isRectangle() const;

    [[nodiscard]] Selection combined(const Selection& other, SelectionMode mode) const;
    /// Invert within the image.
    [[nodiscard]] Selection inverted(Size imageSize) const;
    [[nodiscard]] Selection translated(int dx, int dy) const;
    [[nodiscard]] Selection clipped(const Rect& rect) const;

    /// Outlines as closed polylines on pixel edges (inside on the right, y pointing down).
    /// Basis of the "marching ants".
    [[nodiscard]] std::vector<std::vector<Point>> outline() const;

    friend bool operator==(const Selection& a, const Selection& b);

private:
    struct Data {
        int top = 0;                        ///< y of the first row in `rows`
        std::vector<std::vector<Span>> rows; ///< no empty rows at the start/end
        Rect bounds;
    };
    using Rows = std::vector<std::vector<Span>>;
    static Selection fromRows(int top, Rows rows);

    std::shared_ptr<const Data> m_data;
};

} // namespace zen::core
