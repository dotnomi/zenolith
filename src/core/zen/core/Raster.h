// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <zen/core/Document.h>
#include <zen/core/Selection.h>

#include <cstdint>
#include <unordered_map>
#include <vector>

namespace zen::core {

/// How a color gets onto the layer (OPT-06 blend mode of the tool).
enum class PaintBlend : std::uint8_t {
    Normal,    ///< color is laid over the existing content
    Overwrite, ///< color including transparency replaces the existing content
    Erase,     ///< opacity is removed (eraser)
};

/// Brush tip (OPT-02, OPT-03, OPT-05).
struct BrushShape {
    double width = 2.0;     ///< diameter in pixels
    double hardness = 0.75; ///< 0 … 1: fraction of the radius with full coverage
    bool antialias = true;
};

/// Coverage of a point at distance `distance` from the stroke center (0 … 1).
[[nodiscard]] double brushCoverage(double distance, const BrushShape& brush);

/// A brush stroke on a layer, limited to the document's selection.
///
/// The coverage per pixel is accumulated as a maximum over the whole stroke and composited
/// against the state before the stroke. Overlapping segments therefore do not darken – the
/// stroke looks like a single shape, as in the original.
class StrokeRasterizer {
public:
    StrokeRasterizer(Document& document, int layerIndex, ColorBgra color, PaintBlend blend);

    /// Segment from (x0, y0) to (x1, y1) in image coordinates (pixel centers at +0.5).
    void addSegment(double x0, double y0, double x1, double y1, const BrushShape& brush);
    /// Aliased 1 px line through pixel centers (Pencil).
    void addPixelLine(int x0, int y0, int x1, int y1);

    /// Changed area since the last call (for repainting).
    [[nodiscard]] Rect takeDirtyRect();
    /// State before the stroke (for history and cancel).
    [[nodiscard]] const std::vector<TilePtr>& before() const { return m_before; }
    /// Restores the state before the stroke.
    void revert();
    [[nodiscard]] int layerIndex() const { return m_layerIndex; }

private:
    void cover(int x, int y, std::uint8_t coverage);

    Document& m_document;
    int m_layerIndex;
    ColorBgra m_color;
    PaintBlend m_blend;
    Selection m_selection; ///< paint only inside the selection (empty = everywhere)
    std::vector<TilePtr> m_before;
    std::unordered_map<int, std::vector<std::uint8_t>> m_coverage; ///< per tile
    Rect m_dirty;
    Rect m_total;
};

/// Composite pixel `dst` with `color` and coverage `coverage` (0–255) according to `blend`.
[[nodiscard]] ColorBgra applyPaint(ColorBgra dst, ColorBgra color, std::uint8_t coverage, PaintBlend blend);

/// Similarity for Paint Bucket and Magic Wand (OPT-08): largest channel difference incl. alpha,
/// compared with `tolerance` (0 … 1). Tolerance 0 = only exactly equal colors ⚠︎ check the formula
/// against the original.
[[nodiscard]] bool colorsSimilar(ColorBgra a, ColorBgra b, double tolerance);

enum class FloodMode : std::uint8_t { Contiguous, Global };

/// Area of similar color starting at `seed` in `pixels` (width × height, row by row).
/// Result: mask with 1 for selected pixels.
[[nodiscard]] std::vector<std::uint8_t> floodMask(const std::vector<ColorBgra>& pixels, Size size, Point seed,
                                                  double tolerance, FloodMode mode);

/// Fills the mask on a layer with color. Returns the changed area.
Rect fillMask(TiledSurface& surface, const std::vector<std::uint8_t>& mask, ColorBgra color, PaintBlend blend);

/// Average color of a square (side length `size`, odd) around (x, y).
/// `pixels` is the whole image or the layer (row by row).
[[nodiscard]] ColorBgra sampleAverage(const std::vector<ColorBgra>& pixels, Size imageSize, Point center, int size);

} // namespace zen::core
