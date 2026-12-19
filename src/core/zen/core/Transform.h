// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// Affine transforms, image buffers and sampling for move/rotate/scale (TOOL-02/04),
// image and layer transforms (IMG-xx, LAY-xx).

#include <zen/core/ColorBgra.h>
#include <zen/core/Geometry.h>
#include <zen/core/Selection.h>
#include <zen/core/TiledSurface.h>

#include <cstdint>
#include <vector>

namespace zen::core {

/// x' = a·x + c·y + tx,  y' = b·x + d·y + ty
struct Affine {
    double a = 1;
    double b = 0;
    double c = 0;
    double d = 1;
    double tx = 0;
    double ty = 0;

    static Affine translation(double dx, double dy) { return {1, 0, 0, 1, dx, dy}; }
    static Affine scaling(double sx, double sy) { return {sx, 0, 0, sy, 0, 0}; }
    /// Rotation around the origin; positive angle = clockwise (y points down).
    static Affine rotation(double radians);
    /// Transform around a fixed point: translate(p) · m · translate(−p)
    static Affine around(PointF pivot, const Affine& m);

    [[nodiscard]] PointF map(PointF p) const { return {a * p.x + c * p.y + tx, b * p.x + d * p.y + ty}; }
    [[nodiscard]] double determinant() const { return a * d - b * c; }
    [[nodiscard]] Affine inverted() const;
    [[nodiscard]] bool isTranslation() const { return a == 1 && b == 0 && c == 0 && d == 1; }
    [[nodiscard]] bool isIntegerTranslation() const;

    /// (l · r)(p) = l(r(p))
    friend Affine operator*(const Affine& l, const Affine& r);
    friend bool operator==(const Affine&, const Affine&) = default;
};

/// Contiguous pixel buffer (row length = width).
struct ImageBuffer {
    Size size;
    std::vector<ColorBgra> pixels;

    ImageBuffer() = default;
    explicit ImageBuffer(Size s, ColorBgra fill = ColorBgra::transparent())
        : size(s), pixels(static_cast<std::size_t>(std::max(0, s.width)) * static_cast<std::size_t>(std::max(0, s.height)),
                          fill) {}

    [[nodiscard]] int width() const { return size.width; }
    [[nodiscard]] int height() const { return size.height; }
    [[nodiscard]] ColorBgra* row(int y) { return pixels.data() + static_cast<std::ptrdiff_t>(y) * size.width; }
    [[nodiscard]] const ColorBgra* row(int y) const {
        return pixels.data() + static_cast<std::ptrdiff_t>(y) * size.width;
    }
    [[nodiscard]] ColorBgra& at(int x, int y) { return row(y)[x]; }
    [[nodiscard]] ColorBgra at(int x, int y) const { return row(y)[x]; }
};

/// Surface ↔ buffer
[[nodiscard]] ImageBuffer readSurface(const TiledSurface& surface, const Rect& rect);
[[nodiscard]] ImageBuffer readSurface(const TiledSurface& surface);
[[nodiscard]] TiledSurface surfaceFrom(const ImageBuffer& buffer);

/// Lossless rearrangement of whole surfaces, tile by tile without a full buffer (large images).
enum class Remap : std::uint8_t { FlipHorizontal, FlipVertical, Rotate90, Rotate180, Rotate270 };
[[nodiscard]] TiledSurface remapSurface(const TiledSurface& src, Remap op);

/// Interpolation when moving/rotating/scaling (option of the Move tool).
enum class Interpolation : std::uint8_t { NearestNeighbor, Bilinear, Bicubic };

/// Color at a position in the buffer; pixel centers lie at (i + 0.5, j + 0.5).
/// Everything outside is transparent. Bilinear and bicubic compute premultiplied, with
/// `gammaCorrect` in linear light (gamma mode "Gamma corrected" of the Move tool).
[[nodiscard]] ColorBgra sample(const ImageBuffer& src, double x, double y, Interpolation mode,
                               bool gammaCorrect = false);

/// Integer bounding box of a transformed rectangle.
[[nodiscard]] Rect mappedBounds(const Rect& rect, const Affine& t);

/// Draws `src` (located at `origin` in the image before the transform), transformed by `t`, over `dst`,
/// limited to `clip`. Returns the changed area.
Rect drawTransformed(TiledSurface& dst, const Rect& clip, const ImageBuffer& src, Point origin, const Affine& t,
                     Interpolation mode, bool gammaCorrect = false);

/// Transformed selection (pixel centers), clipped to `clip`.
[[nodiscard]] Selection transformSelection(const Selection& selection, const Affine& t, const Rect& clip);

} // namespace zen::core
