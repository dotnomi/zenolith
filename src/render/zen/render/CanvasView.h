// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <zen/render/TileCache.h>
#include <zen/tools/Tool.h>

#include <QAbstractScrollArea>
#include <QColor>
#include <QPixmap>

#include <memory>
#include <optional>

namespace zen::render {

/// Colors of the canvas surroundings (from the design tokens).
struct CanvasColors {
    QColor background{0xE9, 0xE9, 0xEE};
    QColor dots{0xD2, 0xD2, 0xDA};
    QColor imageShadow{17, 17, 26, 56};
    QColor panelShadow{17, 17, 26, 36};
    QColor checkerA{0xFF, 0xFF, 0xFF};
    QColor checkerB{0xCC, 0xCC, 0xCC};
};

/// The canvas (SHELL-05, SHELL-10): image with checkerboard, shadow, pixel grid,
/// zoom and scrolling. Provides the ToolContext to the tools.
class CanvasView : public QAbstractScrollArea, public tools::ToolContext {
    Q_OBJECT

public:
    explicit CanvasView(QWidget* parent = nullptr);
    ~CanvasView() override;

    void setDocument(core::Document* document);
    void setTool(tools::Tool* tool);
    [[nodiscard]] tools::Tool* tool() const { return m_tool; }
    void setColors(const CanvasColors& colors);

    /// Shadows of the floating panels (viewport coordinates) that lie over the canvas.
    void setPanelShadows(const QVector<QRect>& rects, int radius);

    [[nodiscard]] bool isPixelGridVisible() const { return m_pixelGrid; }
    void setPixelGridVisible(bool visible);

    // Zoom (VIEW-01 … VIEW-05)
    void zoomIn();
    void zoomOut();
    void fitToWindow();
    void actualSize();
    /// New image: fit it if it is larger than the view, otherwise 100 %.
    void fitIfLarger();
    void setScaleCentered(double scale);

    [[nodiscard]] QPointF viewToDoc(QPointF view) const;
    [[nodiscard]] QPointF docToView(QPointF doc) const;

    // tools::ToolContext
    core::Document* document() override { return m_document; }
    [[nodiscard]] double scale() const override { return m_scale; }
    void zoomAt(double newScale, double viewX, double viewY) override;
    void zoomToRect(const tools::RectF& docRect) override;
    void scrollBy(double dx, double dy) override;
    void setCursor(tools::CursorShape shape) override;
    void setOverlayRect(std::optional<tools::RectF> docRect) override;

    /// From this zoom factor on the pixel grid is drawn (check against the original ⚠︎).
    static constexpr double kPixelGridMinScale = 4.0;

signals:
    void scaleChanged(double scale);
    /// Cursor position in image coordinates; `inside` = over the image.
    void cursorMoved(QPoint docPos, bool inside);
    void cursorLeft();

protected:
    void paintEvent(QPaintEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    void scrollContentsBy(int dx, int dy) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void wheelEvent(QWheelEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;
    void keyReleaseEvent(QKeyEvent* event) override;
    void focusOutEvent(QFocusEvent* event) override;
    bool viewportEvent(QEvent* event) override;

private:
    [[nodiscard]] QPointF imageOffset() const;
    [[nodiscard]] QRect imageViewRect() const;
    void updateScrollBars();
    void onDocumentChanged(const core::DocumentChange& change);
    [[nodiscard]] tools::PointerEvent pointerEvent(const QMouseEvent* event) const;
    [[nodiscard]] tools::Tool* activeTool() const;
    void applyCursor(tools::CursorShape shape);
    void rebuildBrushes();
    void drawSoftShadow(QPainter& p, const QRect& rect, int radius, const QColor& color, int spread, int dy) const;

    core::Document* m_document = nullptr;
    int m_listenerId = 0;
    TileCache m_cache;
    double m_scale = 1.0;
    bool m_pixelGrid = false;

    tools::Tool* m_tool = nullptr;
    std::unique_ptr<tools::Tool> m_panTool; ///< for the space bar and middle mouse button
    bool m_spaceHeld = false;
    bool m_temporaryPan = false;
    tools::CursorShape m_toolCursor = tools::CursorShape::Arrow;

    std::optional<tools::RectF> m_overlay;
    QVector<QRect> m_panelShadows;
    int m_panelRadius = 12;
    CanvasColors m_colors;
    QPixmap m_dotsTile;
    QPixmap m_checkerTile;
    double m_wheelAccumulator = 0;
};

} // namespace zen::render
