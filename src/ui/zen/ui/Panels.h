// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <zen/core/Document.h>
#include <zen/tools/ToolRegistry.h>

#include <QColor>
#include <QTimer>
#include <QMargins>
#include <QWidget>

class QButtonGroup;
class QGraphicsOpacityEffect;
class QPropertyAnimation;
class QVBoxLayout;

class QGridLayout;
class QScrollArea;

namespace zen::ui {

class ActionCatalog;
class IconButton;

/// Floating panel over the canvas (SHELL-07). On Wayland an overlay widget instead of a separate window.
/// Semi-transparent, fades out when the mouse leaves it. When docked it sits fixed at its corner
/// of the workspace and moves along on resize; the pin button next to the X detaches it as a
/// separate, freely movable window.
class FloatingPanel : public QWidget {
    Q_OBJECT

public:
    enum class Corner { TopLeft, TopRight, BottomLeft, BottomRight };

    FloatingPanel(const QString& title, QWidget* parent);
    /// Hide the title text (narrow tools window); the header with pin and close stays the same.
    void setTitleVisible(bool visible);

    [[nodiscard]] QVBoxLayout* bodyLayout() const { return m_body; }
    void setAnchor(Corner corner, QPoint margin);
    /// Recompute the position from corner and margin (after the workspace was resized).
    /// As a separate window: only adjust the size, the anchor corner stays put on screen.
    void placeInParent();
    /// Parts of the workspace that panels keep clear of (rulers); the anchor margins count from
    /// the remaining area, so the distance to rulers matches the distance to the window edge.
    void setAreaInsets(const QMargins& insets);
    [[nodiscard]] int headerHeight() const;

    /// Separate tool window (as in the original, extending beyond the main window border) instead
    /// of an overlay in the workspace. On Wayland the compositor decides the position.
    void setDetached(bool detached);
    [[nodiscard]] bool isDetached() const { return m_detached; }
    /// Call before a content change that changes the size: as a separate window the anchor
    /// corner is then kept relative to the previous position.
    void rememberGeometry() { m_anchorGeometry = geometry(); }

    /// Settings ▸ Translucent windows / Animations (apply to all floating panels).
    static void setTranslucencyEnabled(bool enabled);
    static void setAnimationsEnabled(bool enabled);
    [[nodiscard]] static bool translucencyEnabled();

signals:
    void closeRequested();
    /// Pin button: true = detach as a separate window, false = dock again.
    void detachRequested(bool detach);
    void geometryChangedByUser();

protected:
    void paintEvent(QPaintEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void enterEvent(QEnterEvent* event) override;
    void leaveEvent(QEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    void moveEvent(QMoveEvent* event) override;

private:
    void fadeTo(qreal opacity);
    /// Area of the workspace for docked panels (without the insets).
    [[nodiscard]] QRect area() const;

    QString m_title;
    QVBoxLayout* m_body;
    IconButton* m_close = nullptr;
    bool m_titleVisible = true;
    IconButton* m_pin = nullptr;
    Corner m_corner = Corner::TopLeft;
    QPoint m_margin{16, 16};
    QMargins m_insets;
    bool m_dragging = false;
    QPoint m_dragOffset;
    QGraphicsOpacityEffect* m_effect;
    QPropertyAnimation* m_animation;
    QPropertyAnimation* m_windowFade; ///< as a separate window: window opacity instead of an effect
    QTimer m_fadeTimer;
    QWidget* m_dock;                  ///< workspace in which the panel is docked
    bool m_detached = false;
    QRect m_anchorGeometry;
};

/// Tools panel (WIN-TOOLS): all 19 tools, unimplemented ones disabled.
class ToolsPanel : public FloatingPanel {
    Q_OBJECT

public:
    ToolsPanel(const tools::ToolRegistry& registry, QWidget* parent);
    void setCurrentTool(const QString& id);

signals:
    void toolRequested(const QString& id);

private:
    QButtonGroup* m_group;
};

/// History panel (WIN-HIST).
class HistoryPanel : public FloatingPanel {
    Q_OBJECT

public:
    HistoryPanel(ActionCatalog& actions, QWidget* parent);
    void setDocument(core::Document* document);
    void refresh();

signals:
    void positionRequested(int position);

private:
    class HistoryList* m_list;
    IconButton* m_first;
    IconButton* m_last;
    core::Document* m_document = nullptr;
};

/// Layers panel (WIN-LAYERS). Layer editing follows in phase 3.
class LayersPanel : public FloatingPanel {
    Q_OBJECT

public:
    static constexpr int kVisibleLayers = 3; ///< fixed height of the panel in layers

    LayersPanel(ActionCatalog& actions, QWidget* parent);
    void setDocument(core::Document* document);
    void refresh();
    void scheduleThumbnailUpdate();

signals:
    /// Click on a row: activate the layer.
    void layerActivated(int index);
    /// Click on the eye icon.
    void visibilityToggled(int index);
    /// Double-click: layer properties (LAY-09).
    void propertiesRequested(int index);

private:
    class LayerList* m_list;
    QScrollArea* m_scroll;
    QTimer m_thumbnailTimer;
    // What the list showed last time: it only scrolls to the active layer when one of these changes,
    // so toggling a layer further down does not jump back to the top.
    const core::Document* m_shownDocument = nullptr;
    int m_shownActive = -1;
    int m_shownCount = -1;
};

/// Colors panel (WIN-COLORS), compact view. Expanded view and color dialog: phase 2.
class ColorsPanel : public FloatingPanel {
    Q_OBJECT

public:
    explicit ColorsPanel(QWidget* parent);

    [[nodiscard]] QColor primaryColor() const;
    [[nodiscard]] QColor secondaryColor() const;
    /// Sets both colors; reports actual changes only.
    void setColors(QColor primary, QColor secondary);
    void swapColors();
    /// Opens the color dialog (DLG-COLOR) for the primary or secondary color.
    void editColor(bool primary);
    /// Click on a large color swatch: compact = color dialog, expanded = choose the editing target.
    void swatchClicked(bool primary);

    /// "More/Less": color wheel and sliders directly in the panel (WIN-COLORS expanded).
    void setExpanded(bool expanded);
    [[nodiscard]] bool isExpanded() const;

    [[nodiscard]] const QVector<QColor>& palette() const;
    void setPalette(const QVector<QColor>& colors);

signals:
    void primaryColorChanged(const QColor& color);
    void secondaryColorChanged(const QColor& color);
    void expandedChanged(bool expanded);
    void paletteChanged();
    /// Open the palette menu (button below the color swatches) at this screen position.
    void paletteMenuRequested(const QPoint& globalPos);

private:
    void layoutContent();
    void syncEditor();

    class SwatchPair* m_swatches;
    class PaletteGrid* m_palette;
    QWidget* m_paletteTools;      ///< palette buttons (add color, palette menu)
    class IconButton* m_addColor; ///< "Add color to palette": next click into the palette
    class ColorEditor* m_editor;
    QGridLayout* m_grid;
};

/// Own default palette (96 colors: grayscale + hue rows; clean-room, not the original's).

[[nodiscard]] QVector<QColor> defaultPalette();

} // namespace zen::ui
