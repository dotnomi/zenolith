// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <zen/core/Document.h>

#include <QHash>
#include <QImage>

namespace zen::render {

/// Cache for composited image tiles at several resolution levels (mipmaps).
///
/// Level 0 corresponds to 256×256 image pixels; level n covers (256·2ⁿ)² image pixels with at
/// most 256×256 pixels. The images are premultiplied (fast drawing with QPainter).
/// Interim solution until the QRhi renderer.
class TileCache {
public:
    void setDocument(const core::Document* document);

    [[nodiscard]] static int levelSpan(int level) { return core::kTileSize << level; }
    [[nodiscard]] int tilesX(int level) const;
    [[nodiscard]] int tilesY(int level) const;
    [[nodiscard]] int maxLevel() const { return m_maxLevel; }

    /// Image area (image coordinates) of a tile at level `level`.
    [[nodiscard]] core::Rect tileRect(int level, int tx, int ty) const;

    [[nodiscard]] const QImage& tile(int level, int tx, int ty);

    void invalidate(const core::Rect& rect);
    void clear() { m_tiles.clear(); }

private:
    static constexpr qsizetype kMaxCachedTiles = 4096;
    [[nodiscard]] QImage build(int level, int tx, int ty);
    /// Cached tile, or freshly computed without storing it.
    [[nodiscard]] QImage peek(int level, int tx, int ty);
    [[nodiscard]] static quint64 key(int level, int tx, int ty) {
        return (quint64(level) << 48) | (quint64(ty) << 24) | quint64(tx);
    }

    const core::Document* m_document = nullptr;
    QHash<quint64, QImage> m_tiles;
    int m_maxLevel = 0;
};

} // namespace zen::render
