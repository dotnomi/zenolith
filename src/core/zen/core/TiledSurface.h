// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <zen/core/ColorBgra.h>
#include <zen/core/Geometry.h>

#include <array>
#include <cstddef>
#include <memory>
#include <vector>

namespace zen::core {

inline constexpr int kTileSize = 256;
inline constexpr int kMaxImageDimension = 65535;

/// Pixels of a tile (256 × 256, row by row). Tiles at the image edge are only partially used.
class TileData {
public:
    TileData();
    explicit TileData(ColorBgra fill);

    [[nodiscard]] ColorBgra* data() { return m_pixels.data(); }
    [[nodiscard]] const ColorBgra* data() const { return m_pixels.data(); }
    [[nodiscard]] ColorBgra* row(int y) { return m_pixels.data() + static_cast<std::ptrdiff_t>(y) * kTileSize; }
    [[nodiscard]] const ColorBgra* row(int y) const {
        return m_pixels.data() + static_cast<std::ptrdiff_t>(y) * kTileSize;
    }

    /// Shared, fully transparent tile for read access to empty areas.
    static const TileData& transparent();

private:
    std::array<ColorBgra, static_cast<std::size_t>(kTileSize) * kTileSize> m_pixels;
};

using TilePtr = std::shared_ptr<const TileData>;

/// Raster surface of 256×256 tiles with copy-on-write.
///
/// An empty tile (nullptr) counts as fully transparent. Tiles are shared between surfaces,
/// snapshots and the history; only `mutableTile()` copies when needed.
/// Not thread-safe for write access (single writer: UI thread).
class TiledSurface {
public:
    explicit TiledSurface(Size size = {});

    [[nodiscard]] Size size() const { return m_size; }
    [[nodiscard]] int width() const { return m_size.width; }
    [[nodiscard]] int height() const { return m_size.height; }
    [[nodiscard]] Rect bounds() const { return Rect::fromSize(m_size); }
    [[nodiscard]] int tilesX() const { return m_tilesX; }
    [[nodiscard]] int tilesY() const { return m_tilesY; }
    [[nodiscard]] int tileCount() const { return m_tilesX * m_tilesY; }

    /// Image area of a tile, clipped to the surface at the edge.
    [[nodiscard]] Rect tileRect(int tx, int ty) const;
    [[nodiscard]] Rect tileRect(int index) const { return tileRect(index % m_tilesX, index / m_tilesX); }

    /// Read access; never nullptr (empty tiles return the shared transparent tile).
    [[nodiscard]] const TileData& tileData(int tx, int ty) const;
    [[nodiscard]] bool isTileEmpty(int tx, int ty) const { return !m_tiles[indexOf(tx, ty)]; }

    /// Write access with copy-on-write.
    [[nodiscard]] TileData& mutableTile(int tx, int ty);

    [[nodiscard]] ColorBgra pixel(int x, int y) const;
    void setPixel(int x, int y, ColorBgra color);

    /// Fills the whole surface; afterwards all tiles share one instance.
    void fill(ColorBgra color);
    /// Replace single-color tiles with one shared instance per color (fully
    /// transparent ones become empty). Saves a lot of memory for large images.
    void shareUniformTiles();

    /// Copies `rect` (must lie within the surface) row by row to `dst`; stride in pixels.
    void readRect(const Rect& rect, ColorBgra* dst, std::ptrdiff_t dstStride) const;
    void writeRect(const Rect& rect, const ColorBgra* src, std::ptrdiff_t srcStride);

    /// Immutable copy of all tile references (for history and worker threads).
    [[nodiscard]] std::vector<TilePtr> snapshot() const;
    [[nodiscard]] TilePtr tileAt(int index) const { return m_tiles[static_cast<std::size_t>(index)]; }
    void setTileAt(int index, TilePtr tile);

private:
    [[nodiscard]] std::size_t indexOf(int tx, int ty) const {
        return static_cast<std::size_t>(ty) * static_cast<std::size_t>(m_tilesX) + static_cast<std::size_t>(tx);
    }

    Size m_size;
    int m_tilesX = 0;
    int m_tilesY = 0;
    std::vector<std::shared_ptr<TileData>> m_tiles;
};

} // namespace zen::core
