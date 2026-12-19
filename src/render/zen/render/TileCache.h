// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <zen/core/Document.h>

#include <QColorSpace>
#include <QColorTransform>
#include <QHash>
#include <QImage>

#include <optional>

namespace zen::render {

/// Cache for composited image tiles at several resolution levels (mipmaps).
///
/// Level 0 corresponds to 256×256 image pixels; level n covers (256·2ⁿ)² image pixels with at
/// most 256×256 pixels. The images are premultiplied (fast drawing with QPainter).
/// Interim solution until the QRhi renderer.
class TileCache {
public:
    void setDocument(const core::Document* document);

    /// Color-managed display: convert pixels from the image profile (ICC in the document,
    /// else sRGB) to the display color space. The image data itself stays unchanged.
    void setColorManagement(bool enabled, const QColorSpace& display);
    /// true if conversion is active (image and display profiles differ).
    [[nodiscard]] bool colorManaged() const { return m_transform.has_value(); }
    /// Qt cannot process the document profile (e.g. LUT-based) ⚠︎
    [[nodiscard]] bool profileUnsupported() const { return m_profileUnsupported; }
    [[nodiscard]] const QColorSpace& displayColorSpace() const { return m_display; }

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

    void updateTransform();

    const core::Document* m_document = nullptr;
    bool m_colorManagement = true;
    QColorSpace m_display = QColorSpace(QColorSpace::SRgb);
    std::optional<QColorTransform> m_transform;
    bool m_profileUnsupported = false;
    QHash<quint64, QImage> m_tiles;
    int m_maxLevel = 0;
};

} // namespace zen::render
