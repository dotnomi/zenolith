// SPDX-License-Identifier: GPL-3.0-or-later
#include <zen/core/TiledSurface.h>

#include <algorithm>

#include <cassert>
#include <cstring>
#include <stdexcept>

namespace zen::core {

TileData::TileData() : TileData(ColorBgra::transparent()) {}

TileData::TileData(ColorBgra fill) { m_pixels.fill(fill); }

const TileData& TileData::transparent() {
    static const TileData kTransparent;
    return kTransparent;
}

TiledSurface::TiledSurface(Size size) : m_size(size) {
    if (size.width < 0 || size.height < 0 || size.width > kMaxImageDimension || size.height > kMaxImageDimension) {
        throw std::invalid_argument("Invalid surface size");
    }
    m_tilesX = (size.width + kTileSize - 1) / kTileSize;
    m_tilesY = (size.height + kTileSize - 1) / kTileSize;
    m_tiles.resize(static_cast<std::size_t>(m_tilesX) * static_cast<std::size_t>(m_tilesY));
}

Rect TiledSurface::tileRect(int tx, int ty) const {
    return Rect{tx * kTileSize, ty * kTileSize, kTileSize, kTileSize}.intersected(bounds());
}

const TileData& TiledSurface::tileData(int tx, int ty) const {
    const auto& tile = m_tiles[indexOf(tx, ty)];
    return tile ? *tile : TileData::transparent();
}

TileData& TiledSurface::mutableTile(int tx, int ty) {
    auto& tile = m_tiles[indexOf(tx, ty)];
    if (!tile) {
        tile = std::make_shared<TileData>();
    } else if (tile.use_count() > 1) {
        // Shared (snapshot, history or fill()) → copy before writing.
        tile = std::make_shared<TileData>(*tile);
    }
    return *tile;
}

ColorBgra TiledSurface::pixel(int x, int y) const {
    assert(bounds().contains({x, y}));
    return tileData(x / kTileSize, y / kTileSize).row(y % kTileSize)[x % kTileSize];
}

void TiledSurface::setPixel(int x, int y, ColorBgra color) {
    assert(bounds().contains({x, y}));
    mutableTile(x / kTileSize, y / kTileSize).row(y % kTileSize)[x % kTileSize] = color;
}

void TiledSurface::fill(ColorBgra color) {
    if (color.a == 0 && color == ColorBgra::transparent()) {
        for (auto& tile : m_tiles) {
            tile.reset();
        }
        return;
    }
    const auto shared = std::make_shared<TileData>(color);
    for (auto& tile : m_tiles) {
        tile = shared;
    }
}

void TiledSurface::shareUniformTiles() {
    std::vector<std::shared_ptr<TileData>> shared; // few colors: linear search is enough
    for (int ty = 0; ty < m_tilesY; ++ty) {
        for (int tx = 0; tx < m_tilesX; ++tx) {
            auto& tile = m_tiles[indexOf(tx, ty)];
            if (!tile) {
                continue;
            }
            // Only the image part of the tile counts (edge tiles)
            const Rect r = tileRect(tx, ty);
            const ColorBgra first = tile->row(0)[0];
            bool uniform = true;
            for (int y = 0; uniform && y < r.height; ++y) {
                const ColorBgra* row = tile->row(y);
                for (int x = 0; x < r.width; ++x) {
                    if (row[x] != first) {
                        uniform = false;
                        break;
                    }
                }
            }
            if (!uniform) {
                continue;
            }
            if (first == ColorBgra::transparent()) {
                tile.reset();
                continue;
            }
            auto it = std::find_if(shared.begin(), shared.end(),
                                   [&](const std::shared_ptr<TileData>& t) { return t->row(0)[0] == first; });
            if (it == shared.end()) {
                if (shared.size() < 64) {
                    shared.push_back(std::make_shared<TileData>(first));
                    tile = shared.back();
                }
            } else {
                tile = *it;
            }
        }
    }
}

void TiledSurface::readRect(const Rect& rect, ColorBgra* dst, std::ptrdiff_t dstStride) const {
    assert(bounds().intersected(rect) == rect);
    const int tx0 = rect.left() / kTileSize;
    const int tx1 = (rect.right() - 1) / kTileSize;
    const int ty0 = rect.top() / kTileSize;
    const int ty1 = (rect.bottom() - 1) / kTileSize;
    for (int ty = ty0; ty <= ty1; ++ty) {
        for (int tx = tx0; tx <= tx1; ++tx) {
            const Rect part = tileRect(tx, ty).intersected(rect);
            const TileData& tile = tileData(tx, ty);
            for (int y = part.top(); y < part.bottom(); ++y) {
                const ColorBgra* s = tile.row(y - ty * kTileSize) + (part.left() - tx * kTileSize);
                ColorBgra* d = dst + static_cast<std::ptrdiff_t>(y - rect.top()) * dstStride + (part.left() - rect.left());
                std::memcpy(d, s, static_cast<std::size_t>(part.width) * sizeof(ColorBgra));
            }
        }
    }
}

void TiledSurface::writeRect(const Rect& rect, const ColorBgra* src, std::ptrdiff_t srcStride) {
    assert(bounds().intersected(rect) == rect);
    if (rect.isEmpty()) {
        return;
    }
    const int tx0 = rect.left() / kTileSize;
    const int tx1 = (rect.right() - 1) / kTileSize;
    const int ty0 = rect.top() / kTileSize;
    const int ty1 = (rect.bottom() - 1) / kTileSize;
    for (int ty = ty0; ty <= ty1; ++ty) {
        for (int tx = tx0; tx <= tx1; ++tx) {
            const Rect part = tileRect(tx, ty).intersected(rect);
            TileData& tile = mutableTile(tx, ty);
            for (int y = part.top(); y < part.bottom(); ++y) {
                ColorBgra* d = tile.row(y - ty * kTileSize) + (part.left() - tx * kTileSize);
                const ColorBgra* s =
                    src + static_cast<std::ptrdiff_t>(y - rect.top()) * srcStride + (part.left() - rect.left());
                std::memcpy(d, s, static_cast<std::size_t>(part.width) * sizeof(ColorBgra));
            }
        }
    }
}

std::vector<TilePtr> TiledSurface::snapshot() const { return {m_tiles.begin(), m_tiles.end()}; }

void TiledSurface::setTileAt(int index, TilePtr tile) {
    // Tiles are logically immutable once they are shared. Constness is cast away here
    // because mutableTile() copies shared tiles before writing anyway.
    m_tiles[static_cast<std::size_t>(index)] = std::const_pointer_cast<TileData>(std::move(tile));
}

} // namespace zen::core
