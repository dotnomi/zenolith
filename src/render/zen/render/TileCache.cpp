// SPDX-License-Identifier: GPL-3.0-or-later
#include <zen/render/TileCache.h>

#include <zen/core/Compositor.h>

#include <QPainter>

namespace zen::render {

void TileCache::setDocument(const core::Document* document) {
    m_document = document;
    m_tiles.clear();
    updateTransform();
    m_maxLevel = 0;
    if (m_document) {
        const int longest = std::max(m_document->size().width, m_document->size().height);
        while (levelSpan(m_maxLevel) < longest && m_maxLevel < 10) {
            ++m_maxLevel;
        }
    }
}

void TileCache::setColorManagement(bool enabled, const QColorSpace& display) {
    if (enabled == m_colorManagement && display == m_display) {
        return;
    }
    m_colorManagement = enabled;
    m_display = display.isValid() ? display : QColorSpace(QColorSpace::SRgb);
    updateTransform();
    m_tiles.clear();
}

void TileCache::updateTransform() {
    m_transform.reset();
    m_profileUnsupported = false;
    if (!m_document) {
        return;
    }
    // Images without a profile count as sRGB, as in the original.
    QColorSpace source(QColorSpace::SRgb);
    if (const auto& icc = m_document->metadata().iccProfile; !icc.empty()) {
        source =
            QColorSpace::fromIccProfile(QByteArray(reinterpret_cast<const char*>(icc.data()), qsizetype(icc.size())));
        if (!source.isValid()) {
            m_profileUnsupported = true;
            source = QColorSpace(QColorSpace::SRgb);
        }
    }
    if (m_colorManagement && source != m_display) {
        m_transform = source.transformationToColorSpace(m_display);
    }
}

int TileCache::tilesX(int level) const {
    return m_document ? (m_document->size().width + levelSpan(level) - 1) / levelSpan(level) : 0;
}

int TileCache::tilesY(int level) const {
    return m_document ? (m_document->size().height + levelSpan(level) - 1) / levelSpan(level) : 0;
}

core::Rect TileCache::tileRect(int level, int tx, int ty) const {
    const int span = levelSpan(level);
    return core::Rect{tx * span, ty * span, span, span}.intersected(m_document->bounds());
}

const QImage& TileCache::tile(int level, int tx, int ty) {
    const quint64 k = key(level, tx, ty);
    auto it = m_tiles.find(k);
    if (it == m_tiles.end()) {
        // Memory cap (~1 GiB at 256² × 4 B): no screen needs more tiles.
        // A full clear is rare and cheaper than LRU bookkeeping.
        if (m_tiles.size() >= kMaxCachedTiles) {
            m_tiles.clear();
        }
        it = m_tiles.insert(k, build(level, tx, ty));
    }
    return it.value();
}

QImage TileCache::peek(int level, int tx, int ty) {
    const auto it = m_tiles.constFind(key(level, tx, ty));
    return it != m_tiles.cend() ? it.value() : build(level, tx, ty);
}

QImage TileCache::build(int level, int tx, int ty) {
    const core::Rect rect = tileRect(level, tx, ty);
    if (level == 0) {
        QImage img(rect.width, rect.height, QImage::Format_ARGB32);
        core::compositeRect(*m_document, rect, reinterpret_cast<core::ColorBgra*>(img.bits()),
                            img.bytesPerLine() / 4);
        if (m_transform) {
            img.applyColorTransform(*m_transform);
        }
        return img.convertToFormat(QImage::Format_ARGB32_Premultiplied);
    }
    // Assemble from the four tiles of the level below and halve.
    const int shiftChild = level - 1;
    const int childW = (rect.width + (1 << shiftChild) - 1) >> shiftChild;
    const int childH = (rect.height + (1 << shiftChild) - 1) >> shiftChild;
    QImage combined(childW, childH, QImage::Format_ARGB32_Premultiplied);
    combined.fill(Qt::transparent);
    {
        QPainter p(&combined);
        p.setCompositionMode(QPainter::CompositionMode_Source);
        for (int dy = 0; dy < 2; ++dy) {
            for (int dx = 0; dx < 2; ++dx) {
                const int cx = tx * 2 + dx;
                const int cy = ty * 2 + dy;
                if (cx < tilesX(level - 1) && cy < tilesY(level - 1)) {
                    // Only read finer levels, do not store them permanently: otherwise fitting a
                    // 32k image would put every full-resolution tile into memory.
                    p.drawImage(dx * core::kTileSize, dy * core::kTileSize, peek(level - 1, cx, cy));
                }
            }
        }
    }
    const int w = (rect.width + (1 << level) - 1) >> level;
    const int h = (rect.height + (1 << level) - 1) >> level;
    return combined.scaled(w, h, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
}

void TileCache::invalidate(const core::Rect& rect) {
    if (!m_document || rect.isEmpty()) {
        return;
    }
    for (int level = 0; level <= m_maxLevel; ++level) {
        const int span = levelSpan(level);
        for (int ty = rect.top() / span; ty <= (rect.bottom() - 1) / span; ++ty) {
            for (int tx = rect.left() / span; tx <= (rect.right() - 1) / span; ++tx) {
                m_tiles.remove(key(level, tx, ty));
            }
        }
    }
}

} // namespace zen::render
