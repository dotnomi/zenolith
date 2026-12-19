// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <zen/render/TileCache.h>
#include <zen/tools/Tool.h>

#include <QAbstractScrollArea>
#include <QColor>
#include <QPainterPath>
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
    QColor handleBorder{0x5B, 0x4F, 0xE0}; ///< accent: handle border
};

/// Canvas settings (DLG-SETTINGS ▸ User interface, Canvas, Pen & tablet).
struct CanvasOptions {
    bool overscroll = true;          ///< scroll beyond the image edge
    bool autoScroll = true;          ///< auto-scroll at the window edge while drawing
    bool shadow = true;              ///< shadow around the canvas
    std::optional<QColor> background; ///< custom color for the canvas surroundings
    double checkerBrightness = 0.75; ///< brightness of the transparency checkerboard ⚠︎
    std::optional<QColor> transparencyColor; ///< one color under transparent areas instead of the checkerboard
    bool tabletPressure = true;      ///< pass pen pressure to the tools
    bool colorManagement = true;     ///< respect the image profile when displaying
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
    void setOptions(const CanvasOptions& options);
    /// Color space of the screen (colord); invalid = sRGB.
    void setDisplayColorSpace(const QColorSpace& space);
    [[nodiscard]] const QColorSpace& displayColorSpace() const { return m_cache.displayColorSpace(); }
    /// Is the current image currently shown color-managed?
    [[nodiscard]] bool colorManaged() const { return m_cache.colorManaged(); }
    [[nodiscard]] const CanvasOptions& options() const { return m_options; }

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

    /// Zoom and visible image center, to restore them when switching between images.
    struct ViewState {
        double scale = 0; ///< 0 = never shown yet (then fit)
        QPointF center;
    };
    [[nodiscard]] ViewState viewState() const;
    void setViewState(const ViewState& state);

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
    void setOverlayFrame(std::optional<tools::OverlayFrame> frame) override;
    void setOverlayHandles(std::optional<tools::OverlayHandles> handles) override;
    void setOverlayCaret(std::optional<std::array<core::PointF, 2>> line) override;
    [[nodiscard]] tools::TextLayout layoutText(const tools::TextRequest& request) override;
    /// Commit the tool's intermediate state ("Finish", Enter).
    void commitTool();
    /// Hands a pasted image to the active tool (must be "Move Selected Pixels").
    bool pasteIntoTool(core::ImageBuffer image, core::Point origin, const std::string& historyName);
    /// Top-left corner of the visible image area in image coordinates.
    [[nodiscard]] core::Point visibleTopLeft() const;
    tools::ToolSettings& settings() override { return m_settings; }
    core::ColorBgra primaryColor() const override { return m_primary; }
    core::ColorBgra secondaryColor() const override { return m_secondary; }
    void setPrimaryColor(core::ColorBgra color) override;
    void setSecondaryColor(core::ColorBgra color) override;
    void requestTool(const std::string& id) override { emit toolRequested(QString::fromStdString(id)); }
    /// After the tool options changed (redraw the brush preview).
    void settingsChanged();

    /// From this zoom factor on the pixel grid is drawn (check against the original ⚠︎).
    static constexpr double kPixelGridMinScale = 4.0;
    /// Aimed on-screen size of a checkerboard square; the squares are a whole number of image
    /// pixels and sit on the pixel grid, one image pixel each from a zoom of about 600 %.
    static constexpr double kCheckerTargetSize = 8.0;
public:
    /// Side of a checkerboard square in image pixels at the given zoom (at least 1).
    [[nodiscard]] static int checkerCellPixels(double scale);
    /// The image's rectangle on screen, edges rounded to whole pixels.
    [[nodiscard]] QRect imageViewRect() const;
private:

signals:
    void scaleChanged(double scale);
    /// Cursor position in image coordinates; `inside` = over the image.
    void cursorMoved(QPoint docPos, bool inside);
    void cursorLeft();
    void primaryColorChanged(core::ColorBgra color);
    void secondaryColorChanged(core::ColorBgra color);
    /// A tool wants to switch (empty = previous tool).
    void toolRequested(const QString& id);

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
    bool event(QEvent* event) override;
    void inputMethodEvent(QInputMethodEvent* event) override;

private:
    [[nodiscard]] QPointF imageOffset() const;
    void updateScrollBars();
    /// Margin around the image when scrolling (with overscroll up to half the view).
    [[nodiscard]] int marginX() const;
    [[nodiscard]] int marginY() const;
    void autoScrollStep();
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
    std::optional<tools::OverlayFrame> m_frame;
    std::optional<tools::OverlayHandles> m_handles;
    std::optional<std::array<core::PointF, 2>> m_caret;
    QVector<QRect> m_panelShadows;
    int m_panelRadius = 12;
    CanvasColors m_colors;
    CanvasOptions m_options;
    QColorSpace m_display = QColorSpace(QColorSpace::SRgb); // screen profile
    class QTimer* m_autoScrollTimer = nullptr;
    std::optional<QPointF> m_dragPos; ///< last mouse position while a button is pressed (viewport)
    Qt::MouseButtons m_dragButtons;
    Qt::KeyboardModifiers m_dragModifiers;
    double m_pressure = 1.0;
    bool m_tabletDown = false;
    QPixmap m_dotsTile;
    QColor m_checkerDark; ///< second checkerboard color (from the brightness setting)
    double m_wheelAccumulator = 0;
    tools::ToolSettings m_settings;
    core::ColorBgra m_primary = core::ColorBgra::black();
    core::ColorBgra m_secondary = core::ColorBgra::white();
    std::optional<QPointF> m_cursorPos;
    void rebuildSelectionPath();
    QPainterPath m_selectionPath; ///< outline of the selection in image coordinates
    class QTimer* m_antsTimer = nullptr;
    int m_antsOffset = 0; ///< viewport coordinates for the brush preview
};

} // namespace zen::render
