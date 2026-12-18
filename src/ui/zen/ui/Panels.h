// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <zen/core/Document.h>
#include <zen/tools/ToolRegistry.h>

#include <QColor>
#include <QTimer>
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

/// Floating panel above the canvas (SHELL-07: overlay widget).
/// Semi-transparent, draggable, snaps to the nearest corner and fades out when the mouse
/// leaves it.
class FloatingPanel : public QWidget {
    Q_OBJECT

public:
    enum class Corner { TopLeft, TopRight, BottomLeft, BottomRight };

    /// Empty title = grip bar only (tools panel).
    FloatingPanel(const QString& title, QWidget* parent);

    [[nodiscard]] QVBoxLayout* bodyLayout() const { return m_body; }
    void setAnchor(Corner corner, QPoint margin);
    /// Recompute the position from corner and margin (after the workspace was resized).
    /// As a separate window: only adjust the size, the anchor corner stays put on screen.
    void placeInParent();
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

    QString m_title;
    QVBoxLayout* m_body;
    IconButton* m_close = nullptr;
    Corner m_corner = Corner::TopLeft;
    QPoint m_margin{16, 16};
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
};

/// Colors panel (WIN-COLORS), compact view. Expanded view and color dialog: phase 2.
class ColorsPanel : public FloatingPanel {
    Q_OBJECT

public:
    explicit ColorsPanel(QWidget* parent);

    [[nodiscard]] QColor primaryColor() const;
    [[nodiscard]] QColor secondaryColor() const;
    /// Sets both colors; reports actual changes only.
    void setColors(const QColor& primary, const QColor& secondary);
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

private:
    void layoutContent();
    void syncEditor();

    class SwatchPair* m_swatches;
    class PaletteGrid* m_palette;
    class ColorEditor* m_editor;
    QGridLayout* m_grid;
};

/// Own default palette (96 colors: grayscale + hue rows; clean-room, not the original's).

[[nodiscard]] QVector<QColor> defaultPalette();

} // namespace zen::ui
