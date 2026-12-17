// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <zen/core/Document.h>
#include <zen/tools/Tool.h>

#include <QImage>
#include <QTimer>
#include <QWidget>

#include <functional>
#include <optional>

class QHBoxLayout;
class QLabel;
class QMenuBar;
class QScrollArea;
class QSlider;

namespace zen::ui {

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

protected:
    void paintEvent(QPaintEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseDoubleClickEvent(QMouseEvent* event) override;

private:
    bool m_csd;
    QMenuBar* m_menuBar;
    QWidget* m_rightGroup;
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
    void setTool(const tools::ToolInfo& info);
    void setAvailableTools(const std::vector<tools::ToolInfo>& tools);

signals:
    void toolRequested(const QString& id);
    void settingsChanged();
    /// "Finish" of the move tool
    void finishRequested();

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    void addOption(tools::ToolOption option);
    void addChoice(const QString& label, const QString& icon, const QStringList& values, int current,
                   std::function<void(int)> apply);

    Chip* m_toolChip;
    QHBoxLayout* m_options;
    tools::ToolSettings* m_settings = nullptr;
    std::vector<tools::ToolInfo> m_tools;
};

/// Image tab with thumbnail (SHELL-04, one document for now; several from phase 3 on).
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
    /// At most this many tabs are visible without scrolling.
    static constexpr int kVisibleTabs = 5;

signals:
    void currentChanged(int index);
    void closeRequested(int index);

protected:
    void resizeEvent(QResizeEvent* event) override;

private:
    void updateArrows();
    void ensureVisible(int index);

    QScrollArea* m_scroll;
    QWidget* m_strip;
    QHBoxLayout* m_row;
    IconButton* m_left;
    IconButton* m_right;
    QList<ImageTab*> m_tabs;
    int m_current = -1;
};

/// Status bar (SHELL-06): tool hint, selection size, cursor position, unit, zoom.
class StatusBar : public QWidget {
    Q_OBJECT

public:
    StatusBar(ActionCatalog& actions, QWidget* parent);

    void setToolHint(const QString& iconName, const QString& text);
    void setCursorPosition(std::optional<QPoint> pos);
    void setSelectionSize(std::optional<QSize> size);
    void setScale(double scale);
    void setZoomEnabled(bool enabled);

signals:
    void scaleRequested(double scale);

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    QString m_hintIcon;
    QLabel* m_hint;
    QLabel* m_selection;
    QLabel* m_cursor;
    Chip* m_zoomChip;
    QSlider* m_zoomSlider;
};

/// Zoom factor as text ("100 %", "6.25 %").
[[nodiscard]] QString formatZoom(double scale);

} // namespace zen::ui
