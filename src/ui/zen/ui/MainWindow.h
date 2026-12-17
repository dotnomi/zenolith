// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <zen/core/Document.h>
#include <zen/io/FileTypeRegistry.h>
#include <zen/tools/ToolRegistry.h>

#include <QHash>
#include <QWidget>

#include <map>
#include <memory>

namespace zen::render {
class CanvasView;
}

namespace zen::ui {

class ActionCatalog;
class ColorsPanel;
class CommandBar;
class FloatingPanel;
class HistoryPanel;
class ImageTab;
class LayersPanel;
class OptionsBar;
class StatusBar;
class TitleBar;
class ToolsPanel;

/// Workspace: canvas with the floating panels on top (SHELL-05, SHELL-07).
class Workspace : public QWidget {
    Q_OBJECT

public:
    explicit Workspace(QWidget* parent);

    [[nodiscard]] render::CanvasView* canvas() const { return m_canvas; }
    void addPanel(FloatingPanel* panel);
    void updatePanelShadows();

protected:
    void resizeEvent(QResizeEvent* event) override;
    void paintEvent(QPaintEvent* event) override;
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    render::CanvasView* m_canvas;
    QList<FloatingPanel*> m_panels;
};

/// Main window. One document; tabs for several follow in phase 3.
class MainWindow : public QWidget {
    Q_OBJECT

public:
    struct Options {
        bool clientSideDecorations = true;
    };

    explicit MainWindow(const Options& options, QWidget* parent = nullptr);
    ~MainWindow() override;

    /// Opens a file. Shows errors as a dialog and returns false.
    bool openFile(const QString& path);
    void newDocument(core::Size size, double dpi = 96.0);

    [[nodiscard]] core::Document* document() const { return m_document.get(); }
    [[nodiscard]] ActionCatalog& actions() const { return *m_actions; }
    [[nodiscard]] render::CanvasView* canvas() const;
    [[nodiscard]] QString currentToolId() const { return m_toolId; }
    [[nodiscard]] QString documentName() const;
    void setTool(const QString& id);

protected:
    void closeEvent(QCloseEvent* event) override;
    void changeEvent(QEvent* event) override;
    void paintEvent(QPaintEvent* event) override;
    void showEvent(QShowEvent* event) override;
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    void bindActions();
    void setDocument(std::unique_ptr<core::Document> document, const QString& path, const QString& typeId);
    void closeDocument();
    void onDocumentChanged(const core::DocumentChange& change);
    void onHistoryChanged();
    void updateTitle();
    void updateActionStates();
    void togglePanel(const QString& actionId, FloatingPanel* panel, bool visible);
    void updateFrameMargins();

    bool maybeSave();
    bool save();
    bool saveAs();
    bool saveTo(const QString& path, const io::FileType& type, bool askOptions);
    void showNewImageDialog();
    void showOpenDialog();
    [[nodiscard]] QString openFilter() const;
    [[nodiscard]] QString saveFilter(const io::FileType& type) const;

    [[nodiscard]] Qt::Edges edgesAt(QPoint windowPos) const;

    Options m_options;
    io::FileTypeRegistry m_fileTypes;
    tools::ToolRegistry m_tools;
    ActionCatalog* m_actions;
    TitleBar* m_titleBar;
    CommandBar* m_commandBar;
    OptionsBar* m_optionsBar;
    ImageTab* m_imageTab;
    Workspace* m_workspace;
    StatusBar* m_statusBar;
    ToolsPanel* m_toolsPanel;
    HistoryPanel* m_historyPanel;
    LayersPanel* m_layersPanel;
    ColorsPanel* m_colorsPanel;

    std::unique_ptr<core::Document> m_document;
    int m_listenerId = 0;
    QString m_path;
    QString m_typeId;
    bool m_optionsChosen = false;
    std::map<QString, io::PropertyValues> m_saveOptions;
    core::Size m_lastNewSize{800, 600};
    QString m_toolId;
    bool m_resizeCursor = false;
    bool m_shown = false;
};

} // namespace zen::ui
