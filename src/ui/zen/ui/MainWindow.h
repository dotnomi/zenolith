// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <zen/ui/PluginSources.h>

#include <zen/ui/DisplayProfile.h>

#include <zen/ui/Settings.h>

#include <QDBusVariant>

#include <zen/core/Document.h>
#include <zen/io/FileTypeRegistry.h>
#include <zen/tools/ToolRegistry.h>

#include <QHash>
#include <QPointF>
#include <QWidget>

#include <map>
#include <memory>
#include <vector>

class QTimer;

namespace zen::render {
class CanvasView;
}

namespace zen::effects {
class Effect;
}

namespace zen::plugins {
class PluginManager;
}

namespace zen::ui {

class ActionCatalog;
class RecoveryStore;
struct RecoveryEntry;
class ColorsPanel;
class CommandBar;
class FloatingPanel;
class HistoryPanel;
class ImageTabBar;
class LayersPanel;
class OptionsBar;
class Ruler;
class StatusBar;
class TitleBar;
class ToolsPanel;

/// Workspace: canvas with the floating panels on top (SHELL-05, SHELL-07).
class Workspace : public QWidget {
    Q_OBJECT

public:
    explicit Workspace(QWidget* parent);

    [[nodiscard]] render::CanvasView* canvas() const { return m_canvas; }
    [[nodiscard]] Ruler* topRuler() const { return m_top; }
    [[nodiscard]] Ruler* leftRuler() const { return m_left; }
    void setRulersVisible(bool visible);
    [[nodiscard]] bool rulersVisible() const { return m_rulers; }
    void addPanel(FloatingPanel* panel);
    void updatePanelShadows();
    /// Space at the edges that docked panels keep clear of (rulers).
    [[nodiscard]] QMargins panelInsets() const;

protected:
    void resizeEvent(QResizeEvent* event) override;
    void paintEvent(QPaintEvent* event) override;
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    void layoutCanvas();

    render::CanvasView* m_canvas;
    Ruler* m_top;
    Ruler* m_left;
    bool m_rulers = false;
    QList<FloatingPanel*> m_panels;
};

/// Main window with any number of open images in tabs (SHELL-04).
class MainWindow : public QWidget {
    Q_OBJECT

public:
    struct Options {
        bool clientSideDecorations = true;
        /// Plugins of this run (main() owns them); what they add appears in menus and panels.
        const plugins::PluginManager* plugins = nullptr;
    };

    explicit MainWindow(const Options& options, QWidget* parent = nullptr);
    ~MainWindow() override;

    /// Opens a file. Shows errors as a dialog and returns false.
    bool openFile(const QString& path);
    /// Opens several files and brings the window to the front (second program start, SHELL-14).
    void openFiles(const QStringList& paths);
    /// Adds image files as new layers to the current image (LAY-05, drag & drop).
    void importLayers(const QStringList& paths);
    void newDocument(core::Size size, double dpi = 96.0);

    [[nodiscard]] core::Document* document() const { return m_document; }
    [[nodiscard]] int imageCount() const { return int(m_images.size()); }
    [[nodiscard]] int currentImageIndex() const;
    void setCurrentImage(int index);
    /// Closes the current image without asking.
    void closeDocument();
    /// Closes all images, asking for unsaved ones (SHELL-12). false = canceled.
    bool closeAll();
    [[nodiscard]] QStringList recentFiles() const;
    [[nodiscard]] ActionCatalog& actions() const { return *m_actions; }
    [[nodiscard]] render::CanvasView* canvas() const;
    [[nodiscard]] QString currentToolId() const { return m_toolId; }
    [[nodiscard]] QString documentName() const;
    void setTool(const QString& id);
    /// Apply settings (DLG-SETTINGS); `applyTheme` = reapply the color scheme if needed.
    void applySettings(const AppSettings& settings, bool applyTheme = true);
    [[nodiscard]] const AppSettings& appSettings() const { return m_appSettings; }
    void showSettings(int page = 0);
    /// Detach a floating panel as a separate window (pin) or dock it again.
    void setPanelDetached(const QString& key, bool detached);
    /// WIN-RESET: show all panels and dock them at their fixed position.
    void resetPanels();
    /// SHELL-13: offer images of a crashed session (at startup).
    void offerRecovery();
    /// SHELL-13: open an image from a backup (as unsaved, target = original file).
    bool restoreImage(const RecoveryEntry& entry);
    /// SHELL-13: write pending backups immediately (otherwise after kAutosaveDelayMs).
    void autosaveNow();
    /// Re-read the display profile from colord (startup, screen change, profile change).
    void updateDisplayProfile();
    [[nodiscard]] const DisplayProfile& displayProfile() const { return m_displayProfile; }
    [[nodiscard]] RecoveryStore* recovery() const { return m_recovery.get(); }
    static constexpr int kAutosaveDelayMs = 60'000;

    /// Updates (zen/ui/Update.h), at startup: asks once whether to look for updates, then
    /// looks once a day (also while the program keeps running).
    void startUpdateChecks();
    /// Looks for updates in `channel`; `manual` = asked for in the settings (no notice at the end).
    void checkForUpdates(UpdateChannel channel, bool manual);
    /// Looks for newer releases of plugins installed from a repository (with the update check).
    void checkPluginUpdates(bool manual);
    /// Shows the update dialog of the update found.
    void showUpdate();
    [[nodiscard]] Updater* updater() const { return m_updater; }
    /// Plugins of this run, for Settings → Plugins (main() owns them).
    void setPlugins(const plugins::PluginManager* manager) { m_plugins = manager; }
    /// At startup: tells about plugins that were turned off after a crash, and once per plugin
    /// and function that a deprecated function it uses can go with the next stable release.
    void offerPluginNotices();
    /// "Restart Now" after an update: main() starts the new version once the window has closed.
    [[nodiscard]] bool restartRequested() const { return m_restartRequested; }

private slots:
    /// xdg-desktop-portal: the system appearance has changed (LNX-05).
    void onPortalSettingChanged(const QString& ns, const QString& key, const QDBusVariant& value);

protected:
    void closeEvent(QCloseEvent* event) override;
    void moveEvent(QMoveEvent* event) override;
    void changeEvent(QEvent* event) override;
    void paintEvent(QPaintEvent* event) override;
    void showEvent(QShowEvent* event) override;
    bool eventFilter(QObject* watched, QEvent* event) override;
    void dragEnterEvent(QDragEnterEvent* event) override;
    void dropEvent(QDropEvent* event) override;

private:
    void bindActions();
    struct OpenImage {
        std::unique_ptr<core::Document> document;
        QString path;
        QString typeId;
        bool optionsChosen = false;
        double viewScale = 0; ///< 0 = never shown yet
        QPointF viewCenter;
        int listenerId = 0;
        int recoveryKey = 0;          ///< SHELL-13
        bool recoveryPending = false; ///< changed since the last backup
        QString untitledName;         ///< name until it is saved (plugins), empty = "Untitled"
    };
    void scheduleAutosave(OpenImage& image);
    void addDocument(std::unique_ptr<core::Document> document, const QString& path, const QString& typeId);
    void closeImage(int index);
    /// Asks about unsaved changes (and switches to that image to do so).
    bool maybeSaveImage(int index);
    void saveAll();
    [[nodiscard]] int indexOf(const core::Document* document) const;
    [[nodiscard]] QString imageName(const OpenImage& image) const;
    void updateTab(int index);
    void addRecentFile(const QString& path);
    [[nodiscard]] QString currentPath() const { return m_current ? m_current->path : QString(); }
    void onDocumentChanged(const core::DocumentChange& change);
    /// Tells plugins about an event (zen_event_type).
    void pluginEvent(int type, core::Document* document, const QString& text = {});
    void connectPlugins();
    friend struct PluginBridge;
    void onHistoryChanged();
    void updateSelectionStatus();
    void setUnit(int unit);
    void updateUnits();
    void showResizeDialog();
    void showCanvasSizeDialog();
    void showLayerProperties(int index);
    void runEffect(const effects::Effect& effect, bool repeat);
    void importLayerFromFile();
    // Clipboard (EDIT-03 … EDIT-10)
    void copyToClipboard(bool merged);
    void cutToClipboard();
    enum class PasteTarget { Layer, NewLayer, NewImage };
    void paste(PasteTarget target);
    void copySelectionOutline();
    void pasteSelectionOutline(int mode);
    [[nodiscard]] bool clipboardHasImage() const;
    [[nodiscard]] QString clipboardImageFile() const;
    [[nodiscard]] QList<std::pair<QString, FloatingPanel*>> panels() const;
    QList<std::pair<QString, FloatingPanel*>> m_pluginPanels; ///< action ID and panel
    void loadPanelOffsets();
    void savePanelOffsets() const;
    void loadPalette(const QString& path);
    void showPaletteMenu(const QPoint& globalPos);
    void showColorProfileDialog();
    void savePaletteAs();
    static QString paletteFolder();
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
    ImageTabBar* m_tabs;
    Workspace* m_workspace;
    StatusBar* m_statusBar;
    ToolsPanel* m_toolsPanel;
    HistoryPanel* m_historyPanel;
    LayersPanel* m_layersPanel;
    ColorsPanel* m_colorsPanel;

    std::vector<std::unique_ptr<OpenImage>> m_images;
    OpenImage* m_current = nullptr;
    core::Document* m_document = nullptr; ///< document of the current image
    std::map<QString, io::PropertyValues> m_saveOptions;
    core::Size m_lastNewSize{800, 600};
    QString m_toolId;
    QString m_previousToolId;
    DisplayProfile m_displayProfile; ///< display profile (colord) ///< Color Picker "Switch to previous tool"
    int m_unit = 0; ///< MeasurementUnit
    bool m_resizeCursor = false;
    bool m_shown = false;
    bool m_followingMove = false;
    QHash<QString, QPoint> m_panelOffsets;
    AppSettings m_appSettings; ///< undocked panels: offset to the main window

    std::unique_ptr<RecoveryStore> m_recovery;
    QTimer* m_autosaveTimer = nullptr;
    Updater* m_updater = nullptr;
    PluginSources* m_pluginSources = nullptr;
    std::map<QString, PluginRelease> m_pluginUpdates;
    bool m_pluginUpdateCheck = false;
    const plugins::PluginManager* m_plugins = nullptr;
    QTimer* m_updateTimer = nullptr;
    bool m_manualUpdateCheck = false;
    bool m_restartRequested = false;
    int m_nextRecoveryKey = 1;
};

} // namespace zen::ui
