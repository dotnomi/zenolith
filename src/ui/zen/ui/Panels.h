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
    void placeInParent();
    [[nodiscard]] int headerHeight() const;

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
    QTimer m_fadeTimer;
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

private:
    class LayerList* m_list;
    QTimer m_thumbnailTimer;
};

/// Colors panel (WIN-COLORS), compact view. Expanded view and color dialog: phase 2.
class ColorsPanel : public FloatingPanel {
    Q_OBJECT

public:
    explicit ColorsPanel(QWidget* parent);

    [[nodiscard]] QColor primaryColor() const;
    [[nodiscard]] QColor secondaryColor() const;

private:
    class ColorSwatches* m_swatches;
};

/// Own default palette (96 colors: grayscale + hue rows; clean-room, not the original's).

[[nodiscard]] QVector<QColor> defaultPalette();

} // namespace zen::ui
