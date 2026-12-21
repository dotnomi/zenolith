// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <zen/core/Document.h>
#include <zen/tools/Tool.h>

#include <QImage>
#include <QTimer>
#include <QIcon>
#include <QWidget>

#include <functional>
#include <optional>

class QHBoxLayout;
class QLabel;
class QMenuBar;
class QPushButton;
class QScrollArea;
class QSlider;

namespace zen::render {
class CanvasView;
}

class QPainter;
class QRectF;

namespace zen::ui {

/// Application icon in several sizes (window, taskbar).
[[nodiscard]] QIcon appIcon();

/// Draws the application logo into rect (picks the variant that fits the size).
void paintAppLogo(QPainter& painter, const QRectF& rect);

class ActionCatalog;
class Chip;
class IconButton;

/// Title bar with menus, document title, panel toggles and window buttons
/// (SHELL-01, SHELL-08). With the system title bar, title and window buttons are omitted.
class TitleBar : public QWidget {
    Q_OBJECT

public:
    TitleBar(ActionCatalog& actions, bool clientSideDecorations, QWidget* parent);

    void setDocumentTitle(const QString& name, bool modified);
    [[nodiscard]] QMenuBar* menuBar() const { return m_menuBar; }
    void updateWindowState();
    /// Shows the update button for `version`; empty = hide it.
    void setUpdateVersion(const QString& version);

signals:
    void updateClicked();

protected:
    void paintEvent(QPaintEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseDoubleClickEvent(QMouseEvent* event) override;

private:
    bool m_csd;
    QMenuBar* m_menuBar;
    QWidget* m_rightGroup;
    QPushButton* m_update = nullptr;
    IconButton* m_maximize = nullptr;
    QString m_documentName;
    bool m_modified = false;
};

/// Main toolbar (SHELL-02).
class CommandBar : public QWidget {
    Q_OBJECT

public:
    CommandBar(ActionCatalog& actions, QWidget* parent);
};

/// Tool context bar (SHELL-03): tool chip and options as chips.
class OptionsBar : public QWidget {
    Q_OBJECT

public:
    explicit OptionsBar(QWidget* parent);
    /// Tool options edited by the bar (owned by the canvas).
    void setSettings(tools::ToolSettings* settings) { m_settings = settings; }
    /// Inside an OverflowStrip the strip paints the background, not the options bar itself.
    void setPaintsBackground(bool paints) { m_paintsBackground = paints; update(); }
    void setTool(const tools::ToolInfo& info);
    /// Only these options without tool chip and background (Settings ▸ Tools).
    void showOptionsOnly(const std::vector<tools::ToolOption>& options);
    void setAvailableTools(const std::vector<tools::ToolInfo>& tools);

signals:
    void toolRequested(const QString& id);
    void settingsChanged();
    /// Focus back to the canvas (e.g. after choosing a font while typing).
    void focusCanvasRequested();
    /// "Finish" of the move tool
    void finishRequested();

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    void addOption(tools::ToolOption option);
    [[nodiscard]] QIcon shapeIcon(core::ShapeKind kind, int size = 18) const;
    void addChoice(const QString& label, const QString& icon, const QStringList& values, int current,
                   std::function<void(int)> apply);

    Chip* m_toolChip;
    class Divider* m_chipDivider = nullptr;
    bool m_embedded = false;
    bool m_paintsBackground = true;
    QHBoxLayout* m_options;
    tools::ToolSettings* m_settings = nullptr;
    std::vector<tools::ToolInfo> m_tools;
};

/// Image tab with thumbnail (SHELL-04, one document for now; several from phase 3 on).
/// Scaled-down, flattened image for tabs and dialogs.
[[nodiscard]] QImage documentThumbnail(const core::Document& document, QSize box);

class ImageTab : public QWidget {
    Q_OBJECT

public:
    explicit ImageTab(QWidget* parent);
    void setDocument(const core::Document* document, const QString& name, bool modified);
    void scheduleThumbnailUpdate();
    void setSelected(bool selected);
    [[nodiscard]] bool isSelected() const { return m_selected; }
    [[nodiscard]] const core::Document* document() const { return m_document; }

    [[nodiscard]] QSize sizeHint() const override;

signals:
    void clicked();
    void closeRequested();

protected:
    void paintEvent(QPaintEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;

private:
    void rebuildThumbnail();
    [[nodiscard]] QPointF closeCenter() const { return {width() - 14.0, height() / 2.0}; }

    const core::Document* m_document = nullptr;
    QString m_name;
    bool m_modified = false;
    bool m_selected = true;
    QImage m_thumbnail;
    QTimer m_timer;
};

/// Image tabs (SHELL-04): one tab per open image, arrows for scrolling on overflow.
class ImageTabBar : public QWidget {
    Q_OBJECT

public:
    explicit ImageTabBar(QWidget* parent);

    [[nodiscard]] int count() const { return int(m_tabs.size()); }
    [[nodiscard]] int currentIndex() const { return m_current; }
    [[nodiscard]] ImageTab* tab(int index) const { return m_tabs.value(index); }
    int addTab(const core::Document* document, const QString& name, bool modified);
    void removeTab(int index);
    void setCurrentIndex(int index);
    void updateTab(int index, const QString& name, bool modified);
    /// Room for all tabs plus arrows; the bar takes the free width of the row and scrolls when it
    /// is narrower than that.
    [[nodiscard]] QSize sizeHint() const override;
    [[nodiscard]] QSize minimumSizeHint() const override;

signals:
    void currentChanged(int index);
    void closeRequested(int index);

protected:
    void resizeEvent(QResizeEvent* event) override;

private:
    void updateArrows();
    void updateWidth();
    void fitToWidth();
    void freeze();
    void ensureVisible(int index);

    QScrollArea* m_scroll;
    QWidget* m_strip;
    QHBoxLayout* m_row;
    IconButton* m_left;
    IconButton* m_right;
    QList<ImageTab*> m_tabs;
    int m_current = -1;
    bool m_frozen = false;
    int m_scrollTarget = -1; ///< desired scroll position, even while the area is still growing
};

/// Horizontal strip whose content is never squeezed: if it does not fit, arrows appear on the
/// left/right. Hovering moves the content along, a click jumps a step, the mouse wheel scrolls.
/// Holds the tool options (SHELL-03) so long bars such as for shapes do not collapse.
class OverflowStrip : public QWidget {
    Q_OBJECT

public:
    OverflowStrip(QWidget* content, QWidget* parent);
    [[nodiscard]] int offset() const;
    [[nodiscard]] bool overflowing() const;

protected:
    void paintEvent(QPaintEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    void updateArrows();
    void scrollBy(int dx);

    QWidget* m_content;
    QScrollArea* m_scroll;
    IconButton* m_left;
    IconButton* m_right;
    QTimer m_hover;
    int m_hoverStep = 0;
};

/// Unit of measurement for rulers and status bar (VIEW-08).
enum class MeasurementUnit { Pixel, Inch, Centimeter };
[[nodiscard]] QString unitSuffix(MeasurementUnit unit); ///< "px", "in", "cm"
/// Pixels → unit at `dpi`.
[[nodiscard]] double toUnit(double pixels, MeasurementUnit unit, double dpi);
/// Value in the unit as text (pixels as integers, otherwise two decimal places ⚠︎).
[[nodiscard]] QString formatMeasure(double pixels, MeasurementUnit unit, double dpi);

/// Status bar (SHELL-06): tool hint, selection size, cursor position, unit, zoom.
class StatusBar : public QWidget {
    Q_OBJECT

public:
    StatusBar(ActionCatalog& actions, QWidget* parent);

    void setToolHint(const QString& iconName, const QString& text);
    void setCursorPosition(std::optional<QPoint> pos);
    void setSelectionSize(std::optional<QSize> size);
    void setUnit(MeasurementUnit unit, double dpi);
    void setScale(double scale);
    void setZoomEnabled(bool enabled);
    /// A text of a plugin, right of the tool hint; hidden while empty.
    QLabel* addExtraLabel(const QString& objectName);

signals:
    void scaleRequested(double scale);

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    QString m_hintIcon;
    QLabel* m_hint;
    int m_extraCount = 0;
    QLabel* m_selection;
    QLabel* m_cursor;
    Chip* m_unitChip;
    MeasurementUnit m_unit = MeasurementUnit::Pixel;
    double m_dpi = 96;
    std::optional<QPoint> m_lastCursor;
    std::optional<QSize> m_lastSelection;
    Chip* m_zoomChip;
    QSlider* m_zoomSlider;
};

/// Ruler at the top or left of the canvas (SHELL-09).
class Ruler : public QWidget {
    Q_OBJECT

public:
    static constexpr int kThickness = 20; ///< ⚠︎ size not measured in the original

    Ruler(Qt::Orientation orientation, render::CanvasView* canvas, QWidget* parent);
    void setUnit(MeasurementUnit unit, double dpi);
    /// Mouse cursor in image coordinates (marker), nullopt = none.
    void setMarker(std::optional<double> docPos);
    /// Highlighted range (selection) in image coordinates.
    void setHighlight(std::optional<std::pair<double, double>> range);

protected:
    void paintEvent(QPaintEvent* event) override;
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    /// Canvas view coordinate → own coordinate.
    [[nodiscard]] double viewToRuler(double v) const;

    Qt::Orientation m_orientation;
    render::CanvasView* m_canvas;
    MeasurementUnit m_unit = MeasurementUnit::Pixel;
    double m_dpi = 96;
    std::optional<double> m_marker;
    std::optional<std::pair<double, double>> m_highlight;
};

/// Zoom factor as text ("100 %", "6.25 %").

[[nodiscard]] QString formatZoom(double scale);

} // namespace zen::ui
