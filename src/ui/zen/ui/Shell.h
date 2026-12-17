// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <zen/core/Document.h>
#include <zen/tools/Tool.h>

#include <QImage>
#include <QTimer>
#include <QWidget>

#include <optional>

class QHBoxLayout;
class QLabel;
class QMenuBar;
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
    void setTool(const tools::ToolInfo& info);
    void setAvailableTools(const std::vector<tools::ToolInfo>& tools);

signals:
    void toolRequested(const QString& id);

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    Chip* m_toolChip;
    QHBoxLayout* m_options;
    std::vector<tools::ToolInfo> m_tools;
};

/// Image tab with thumbnail (SHELL-04, one document for now; several from phase 3 on).
class ImageTab : public QWidget {
    Q_OBJECT

public:
    explicit ImageTab(QWidget* parent);
    void setDocument(const core::Document* document, const QString& name, bool modified);
    void scheduleThumbnailUpdate();

    [[nodiscard]] QSize sizeHint() const override;

signals:
    void closeRequested();

protected:
    void paintEvent(QPaintEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;

private:
    void rebuildThumbnail();

    const core::Document* m_document = nullptr;
    QString m_name;
    bool m_modified = false;
    QImage m_thumbnail;
    QTimer m_timer;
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
