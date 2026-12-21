// SPDX-License-Identifier: GPL-3.0-or-later
#include <zen/ui/MainWindow.h>
#include <zen/ui/Language.h>

#include <zen/core/Clipboard.h>
#include <zen/plugins/Host.h>
#include <zen/ui/PluginSources.h>
#include <zen/ui/PluginUi.h>
#include <zen/plugins/PluginManager.h>
#include <zen/core/Compositor.h>
#include <zen/core/ImageOperations.h>
#include <zen/core/LayerOperations.h>
#include <zen/core/SelectionOperations.h>
#include <zen/io/PaletteFile.h>
#include <zen/io/FileAccess.h>
#include <zen/render/CanvasView.h>
#include <zen/tools/ZoomLevels.h>
#include <zen/ui/ActionCatalog.h>
#include <zen/ui/BuildInfo.h>
#include <zen/ui/CrashReport.h>
#include <zen/ui/Dialogs.h>
#include <zen/ui/DisplayProfile.h>
#include <zen/ui/EffectDialog.h>
#include <zen/ui/Integration.h>
#include <zen/ui/Panels.h>
#include <zen/ui/Recovery.h>
#include <zen/ui/WhatsNew.h>
#include <zen/ui/SettingsDialog.h>
#include <zen/ui/Shell.h>
#include <zen/ui/Theme.h>
#include <zen/ui/Translate.h>
#include <zen/ui/UpdateDialog.h>

#include <QLabel>
#include <QPointer>
#include <QScrollArea>
#include <QAction>
#include <QActionGroup>
#include <QApplication>
#include <QColorSpace>
#include <QColorTransform>
#include <QDropEvent>
#include <QDragEnterEvent>
#include <QClipboard>
#include <QDBusConnection>
#include <QLocale>
#include <QMimeData>
#include <QCloseEvent>
#include <QFile>
#include <QFileDialog>
#include <QDir>
#include <QMenu>
#include <QUrl>
#include <QStandardPaths>
#include <QDesktopServices>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QMouseEvent>
#include <QPainter>
#include <QSettings>
#include <QMoveEvent>
#include <QShortcut>
#include <QTimer>
#include <QVBoxLayout>
#include <QWindow>

#include <algorithm>
#include <cstring>
#include <filesystem>
#include <optional>
#include <set>

namespace zen::ui {

using tokens::ThemeColors;
namespace m = tokens::metrics;

namespace {

constexpr int kResizeBorder = 6;

QColor toQColor(core::ColorBgra c) { return QColor(c.r, c.g, c.b, c.a); }
core::ColorBgra toBgra(const QColor& c) {
    const QColor rgb = c.toRgb();
    return core::ColorBgra::fromRgba(std::uint8_t(rgb.red()), std::uint8_t(rgb.green()), std::uint8_t(rgb.blue()),
                                     std::uint8_t(rgb.alpha()));
}

std::filesystem::path toFsPath(const QString& path) { return {QFile::encodeName(path).toStdString()}; }

constexpr auto kSelectionMime = "application/x-zenolith-selection";

// ColorBgra is stored as B, G, R, A in memory – exactly QImage::Format_ARGB32 (little endian).
QImage toQImage(const core::ImageBuffer& buffer) {
    QImage image(buffer.width(), buffer.height(), QImage::Format_ARGB32);
    for (int y = 0; y < buffer.height(); ++y) {
        std::memcpy(image.scanLine(y), buffer.row(y), std::size_t(buffer.width()) * sizeof(core::ColorBgra));
    }
    return image;
}

core::ImageBuffer toBuffer(const QImage& source) {
    const QImage image = source.convertToFormat(QImage::Format_ARGB32);
    core::ImageBuffer buffer({image.width(), image.height()});
    for (int y = 0; y < image.height(); ++y) {
        std::memcpy(buffer.row(y), image.constScanLine(y), std::size_t(image.width()) * sizeof(core::ColorBgra));
    }
    return buffer;
}

QString extensionPatterns(const io::FileTypeInfo& info) {
    QStringList patterns;
    for (const std::string& ext : info.extensions) {
        patterns << QStringLiteral("*.") + QString::fromStdString(ext);
    }
    return patterns.join(u' ');
}

QString filterFor(const io::FileTypeInfo& info) {
    return QStringLiteral("%1 (%2)").arg(tx(info.name), extensionPatterns(info));
}

} // namespace

// --- Workspace --------------------------------------------------------------------------------

Workspace::Workspace(QWidget* parent)
    : QWidget(parent), m_canvas(new render::CanvasView(this)), m_top(new Ruler(Qt::Horizontal, m_canvas, this)),
      m_left(new Ruler(Qt::Vertical, m_canvas, this)) {
    m_canvas->setColors(Theme::canvasColors());
    m_canvas->setFrameShape(QFrame::NoFrame);
    m_top->hide();
    m_left->hide();
}

void Workspace::setRulersVisible(bool visible) {
    m_rulers = visible;
    m_top->setVisible(visible);
    m_left->setVisible(visible);
    layoutCanvas();
    for (FloatingPanel* panel : m_panels) {
        panel->setAreaInsets(panelInsets());
    }
    updatePanelShadows();
    update();
}

QMargins Workspace::panelInsets() const {
    // Panels keep the same distance to the rulers as to the window edges.
    const int r = m_rulers ? 1 + Ruler::kThickness : 0;
    return {m_rulers ? Ruler::kThickness : 0, r, 0, 0};
}

void Workspace::layoutCanvas() {
    const int r = m_rulers ? Ruler::kThickness : 0;
    m_canvas->setGeometry(r, 1 + r, width() - r, height() - 1 - r);
    m_top->setGeometry(r, 1, width() - r, r);
    m_left->setGeometry(0, 1 + r, r, height() - 1 - r);
    for (FloatingPanel* panel : m_panels) {
        panel->raise();
    }
}

void Workspace::addPanel(FloatingPanel* panel) {
    m_panels.append(panel);
    panel->setAreaInsets(panelInsets());
    panel->installEventFilter(this);
    connect(panel, &FloatingPanel::geometryChangedByUser, this, &Workspace::updatePanelShadows);
    panel->raise();
}

void Workspace::resizeEvent(QResizeEvent* event) {
    QWidget::resizeEvent(event);
    layoutCanvas();
    for (FloatingPanel* panel : m_panels) {
        if (!panel->isDetached()) {
            panel->placeInParent();
        }
    }
    updatePanelShadows();
}

void Workspace::paintEvent(QPaintEvent* /*event*/) {
    QPainter p(this);
    p.fillRect(QRect(0, 0, width(), 1), Theme::color(&ThemeColors::borderSubtle));
    if (m_rulers) { // corner between the rulers
        p.fillRect(QRect(0, 1, Ruler::kThickness, Ruler::kThickness), Theme::color(&ThemeColors::bgToolbar));
        p.setPen(Theme::color(&ThemeColors::borderSubtle));
        p.drawLine(Ruler::kThickness - 1, 1, Ruler::kThickness - 1, Ruler::kThickness);
        p.drawLine(0, Ruler::kThickness, Ruler::kThickness - 1, Ruler::kThickness);
    }
}

bool Workspace::eventFilter(QObject* watched, QEvent* event) {
    if (m_panels.contains(static_cast<FloatingPanel*>(watched))) {
        switch (event->type()) {
        case QEvent::Show:
        case QEvent::Hide:
        case QEvent::Move:
        case QEvent::Resize:
            QTimer::singleShot(0, this, &Workspace::updatePanelShadows);
            break;
        default:
            break;
        }
    }
    return QWidget::eventFilter(watched, event);
}

void Workspace::updatePanelShadows() {
    QVector<QRect> rects;
    for (FloatingPanel* panel : m_panels) {
        if (panel->isVisible() && !panel->isDetached()) {
            const QPoint topLeft = m_canvas->viewport()->mapFrom(this, panel->geometry().topLeft());
            rects.append(QRect(topLeft, panel->size()));
        }
    }
    m_canvas->setPanelShadows(rects, m::floatRadius);
}

// --- MainWindow -------------------------------------------------------------------------------

/// The functions of the plugin API that need the window (zen_active_document, colors, …).
struct PluginBridge {
    static inline MainWindow* window = nullptr;

    static zen_document* activeDocument() {
        return window && window->m_document ? reinterpret_cast<zen_document*>(window->m_document) : nullptr;
    }
    static int32_t openDocument(zen_document* document, const char* name) {
        std::unique_ptr<core::Document> d = plugins::host::takeDocument(document);
        if (!window || !d) {
            return -1;
        }
        if (d->layerCount() == 0) {
            core::Layer layer;
            layer.name = "Background";
            layer.surface = core::TiledSurface(d->size());
            d->addLayer(std::move(layer));
        }
        const QString title = QString::fromUtf8(name ? name : "");
        window->addDocument(std::move(d), QString(), QString());
        if (!title.isEmpty() && window->m_current) {
            window->m_current->untitledName = title;
            window->updateTab(window->currentImageIndex());
            window->updateTitle();
        }
        return 0;
    }
    static zen_color color(bool primary) {
        if (!window) {
            return {};
        }
        const QColor c = primary ? window->m_colorsPanel->primaryColor() : window->m_colorsPanel->secondaryColor();
        return {uint8_t(c.blue()), uint8_t(c.green()), uint8_t(c.red()), uint8_t(c.alpha())};
    }
    static zen_color primary() { return color(true); }
    static zen_color secondary() { return color(false); }
    static void setColor(bool primary, zen_color c) {
        if (window) {
            const QColor q(c.r, c.g, c.b, c.a);
            window->m_colorsPanel->setColors(primary ? q : window->m_colorsPanel->primaryColor(),
                                             primary ? window->m_colorsPanel->secondaryColor() : q);
        }
    }
    static void setPrimary(zen_color c) { setColor(true, c); }
    static void setSecondary(zen_color c) { setColor(false, c); }
    static void message(zen_plugin* /*plugin*/, const char* title, const char* text) {
        showMessage(window, QString::fromUtf8(title ? title : ""), QString::fromUtf8(text ? text : ""), {tx("OK")}, 0);
    }
    static int32_t beginEdit(zen_document* document, const char* name) {
        auto* d = reinterpret_cast<core::Document*>(document);
        if (window && d == window->m_document && !plugins::host::insideToolCallback()) {
            window->canvas()->commitTool(); // a running tool edit ends first
        }
        return plugins::host::beginEdit(d, QString::fromUtf8(name ? name : "")) ? 0 : -1;
    }
    static int32_t endEdit(zen_document* document, int32_t keep) {
        return plugins::host::endEdit(reinterpret_cast<core::Document*>(document), keep != 0) ? 0 : -1;
    }
    static void showPanel(zen_plugin* plugin, const char* id, int32_t visible) {
        if (!window || !plugin || !id) {
            return;
        }
        const QString full = plugins::contributionId(QString::fromUtf8(plugin->id), QString::fromUtf8(id));
        for (const auto& [key, panel] : window->m_pluginPanels) {
            if (key == full) {
                window->togglePanel(key, panel, visible != 0);
            }
        }
    }
    static int32_t runDialog(zen_plugin* /*plugin*/, const char* title, zen_build_fn build, void* user, const char* ok) {
        return runPluginDialog(window, QString::fromUtf8(title ? title : ""), build, user, QString::fromUtf8(ok ? ok : ""));
    }
    static void fill(zen_host_table& t) {
        fillPluginUi(t);
        t.zen_show_panel = showPanel;
        t.zen_run_dialog = runDialog;
        t.zen_active_document = activeDocument;
        t.zen_open_document = openDocument;
        t.zen_primary_color = primary;
        t.zen_secondary_color = secondary;
        t.zen_set_primary_color = setPrimary;
        t.zen_set_secondary_color = setSecondary;
        t.zen_show_message = message;
        t.zen_document_begin_edit = beginEdit;
        t.zen_document_end_edit = endEdit;
    }
};

namespace {

/// Zenolith's tools and those of plugins (also in the tool catalog of the panels).
tools::ToolRegistry toolsWithPlugins(const plugins::PluginManager* manager) {
    tools::ToolRegistry registry = tools::ToolRegistry::createDefault();
    std::vector<tools::ToolInfo> extra;
    if (manager) {
        for (const auto& tool : manager->contributions().tools) {
            registry.add(plugins::borrowTool(*tool));
            extra.push_back(tool->info());
        }
    }
    tools::setExtraTools(std::move(extra));
    return registry;
}

/// Menu entries of what plugins add.
std::vector<ActionCatalog::ExtraAction> pluginActions(const plugins::PluginManager* manager) {
    std::vector<ActionCatalog::ExtraAction> extra;
    if (!manager) {
        return extra;
    }
    for (const auto& fx : manager->contributions().effects) {
        const effects::EffectInfo info = fx->info();
        ActionCatalog::ExtraAction a;
        a.spec = {QString::fromStdString(info.inventoryId), QString::fromStdString(info.name),
                  QString::fromStdString(info.shortcut), QString::fromStdString(info.icon), false, info.hasDialog};
        const bool adjustment = info.category == "Adjustments";
        a.menus << (adjustment ? QStringLiteral("Adjustments")
                               : QStringLiteral("Effects/") + QString::fromStdString(info.category));
        extra.push_back(std::move(a));
    }
    for (const plugins::Page& panel : manager->contributions().panels) {
        ActionCatalog::ExtraAction a;
        a.spec = {panel.id, panel.title, QString(), panel.icon, true, false};
        a.titleBar = true;
        extra.push_back(std::move(a));
    }
    for (const plugins::Command& c : manager->contributions().commands) {
        ActionCatalog::ExtraAction a;
        a.spec = {c.id, c.name, c.shortcut, c.icon, false, c.opensDialog};
        a.menus = c.menus;
        a.commandBar = c.commandBar;
        a.titleBar = c.titleBar;
        extra.push_back(std::move(a));
    }
    return extra;
}

} // namespace

MainWindow::MainWindow(const Options& options, QWidget* parent)
    : QWidget(parent), m_options(options), m_fileTypes(io::FileTypeRegistry::createDefault()),
      m_tools(toolsWithPlugins(options.plugins)), m_actions(new ActionCatalog(this, pluginActions(options.plugins))),
      m_titleBar(new TitleBar(*m_actions, options.clientSideDecorations, this)),
      m_commandBar(new CommandBar(*m_actions, this)), m_optionsBar(new OptionsBar(this)), m_tabs(new ImageTabBar(this)),
      m_workspace(new Workspace(this)), m_statusBar(new StatusBar(*m_actions, this)),
      m_toolsPanel(new ToolsPanel(m_tools, m_workspace)), m_historyPanel(new HistoryPanel(*m_actions, m_workspace)),
      m_layersPanel(new LayersPanel(*m_actions, m_workspace)), m_colorsPanel(new ColorsPanel(m_workspace)) {
    setObjectName(QStringLiteral("mainWindow"));
    m_plugins = options.plugins;
    PluginBridge::window = this;
    plugins::host::setUiFiller(&PluginBridge::fill);
    if (m_plugins) {
        for (const auto& type : m_plugins->contributions().fileTypes) {
            m_fileTypes.add(plugins::borrowFileType(*type));
        }
    }
    setWindowTitle(QString::fromUtf8(build::kProjectName));
    setMinimumSize(720, 480);
    // SHELL-13: regularly back up images with unsaved changes.
    m_recovery = std::make_unique<RecoveryStore>();
    m_autosaveTimer = new QTimer(this);
    m_autosaveTimer->setSingleShot(true);
    connect(m_autosaveTimer, &QTimer::timeout, this, &MainWindow::autosaveNow);
    // Updates: startUpdateChecks() asks and starts the hourly look whether the daily check is due.
    m_updater = new Updater(this);
    m_pluginSources = new PluginSources(this);
    m_updateTimer = new QTimer(this);
    m_updateTimer->setInterval(60 * 60 * 1000);
    connect(m_updateTimer, &QTimer::timeout, this, [this] {
        if (m_appSettings.checkForUpdates.value_or(false) && Updater::checkDue()) {
            checkForUpdates(m_appSettings.updateChannel, false);
        }
    });
    if (m_options.clientSideDecorations) {
        setWindowFlag(Qt::FramelessWindowHint);
        setAttribute(Qt::WA_Hover);
        qApp->installEventFilter(this);
    }

    auto* root = new QVBoxLayout(this);
    root->setSpacing(0);
    root->addWidget(m_titleBar);
    connect(m_titleBar, &TitleBar::updateClicked, this, &MainWindow::showUpdate);
    connect(m_updater, &Updater::stateChanged, this, [this](Updater::State state) {
        const bool manual = m_manualUpdateCheck;
        if (state == Updater::State::Available || state == Updater::State::UpToDate || state == Updater::State::Failed) {
            m_manualUpdateCheck = false;
        }
        if (state == Updater::State::UpToDate) {
            m_titleBar->setUpdateVersion({});
        }
        if (state != Updater::State::Available) {
            return;
        }
        const QString version = m_updater->available()->version;
        m_titleBar->setUpdateVersion(version);
        // A notice once per version, unless the user is busy with a dialog (the button stays).
        QSettings settings;
        if (!manual && settings.value(QStringLiteral("updates/notified")).toString() != version &&
            !QApplication::activeModalWidget()) {
            settings.setValue(QStringLiteral("updates/notified"), version);
            showUpdate();
        }
    });

    // At the top the command bar with the images to its right (all the free width), below it
    // the tool options across the full width; if they do not fit, the bar scrolls instead of squeezing.
    // Fixed height: whether images are open or not, the canvas below does not jump
    auto* commandArea = new QWidget(this);
    commandArea->setFixedHeight(std::max(m::toolbarHeight, m::imageTabHeight) + 2);
    auto* commandRow = new QHBoxLayout(commandArea);
    commandRow->setContentsMargins(0, 1, 10, 1);
    commandRow->setSpacing(10);
    commandRow->addWidget(m_commandBar, 0, Qt::AlignVCenter);
    commandRow->addStretch(1);
    commandRow->addWidget(m_tabs, 0, Qt::AlignVCenter);
    root->addWidget(commandArea);
    auto* optionsRow = new QHBoxLayout;
    optionsRow->setContentsMargins(8, 0, 10, 3);
    m_optionsBar->setPaintsBackground(false);
    optionsRow->addWidget(new OverflowStrip(m_optionsBar, this));
    root->addLayout(optionsRow);
    root->addWidget(m_workspace, 1);
    root->addWidget(m_statusBar);
    updateFrameMargins();

    // Floating panels at their start positions (as in the original: Tools and Colors on the left,
    // History and Layers on the right).
    const QPoint margin(16, 16);
    m_toolsPanel->setAnchor(FloatingPanel::Corner::TopLeft, margin);
    m_colorsPanel->setAnchor(FloatingPanel::Corner::BottomLeft, margin);
    m_historyPanel->setAnchor(FloatingPanel::Corner::TopRight, margin);
    m_layersPanel->setAnchor(FloatingPanel::Corner::BottomRight, margin);
    for (FloatingPanel* panel : std::initializer_list<FloatingPanel*>{m_toolsPanel, m_colorsPanel, m_historyPanel, m_layersPanel}) {
        m_workspace->addPanel(panel);
    }
    // Panels of plugins: hidden at first, below History on the right when shown.
    if (m_plugins) {
        int n = 0;
        for (const plugins::Page& page : m_plugins->contributions().panels) {
            auto* panel = new FloatingPanel(page.title, m_workspace);
            panel->setObjectName(page.id);
            // Scrolls when it is taller than the space it gets.
            auto* scroll = new QScrollArea(panel);
            scroll->setProperty("flat", true);
            scroll->setWidgetResizable(true);
            scroll->setFrameShape(QFrame::NoFrame);
            scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
            QWidget* content = buildPluginContent(page.build, page.user, scroll);
            content->setMinimumWidth(240);
            scroll->setWidget(content);
            scroll->setMinimumSize(256, std::min(480, content->sizeHint().height()));
            panel->bodyLayout()->addWidget(scroll);
            panel->setAnchor(FloatingPanel::Corner::TopRight, margin + QPoint(24 * n, 24 * n));
            m_workspace->addPanel(panel);
            panel->hide();
            m_pluginPanels.append({page.id, panel});
            ++n;
        }
    }

    std::vector<tools::ToolInfo> available;
    for (const auto& tool : m_tools.all()) {
        available.push_back(tool->info());
    }
    m_optionsBar->setAvailableTools(available);
    m_optionsBar->setSettings(&m_workspace->canvas()->settings());
    connect(m_optionsBar, &OptionsBar::settingsChanged, m_workspace->canvas(), &render::CanvasView::settingsChanged);
    connect(m_optionsBar, &OptionsBar::focusCanvasRequested, m_workspace->canvas(),
            [canvas = m_workspace->canvas()] { canvas->setFocus(Qt::OtherFocusReason); });
    connect(m_optionsBar, &OptionsBar::finishRequested, m_workspace->canvas(), &render::CanvasView::commitTool);

    bindActions();
    connectPlugins();

    auto* canvas = m_workspace->canvas();
    connect(canvas, &render::CanvasView::scaleChanged, this, [this](double scale) {
        m_statusBar->setScale(scale);
        updateActionStates();
    });
    connect(canvas, &render::CanvasView::cursorMoved, this, [this](QPoint pos, bool /*inside*/) {
        m_statusBar->setCursorPosition(pos);
        m_workspace->topRuler()->setMarker(pos.x() + 0.5);
        m_workspace->leftRuler()->setMarker(pos.y() + 0.5);
    });
    connect(canvas, &render::CanvasView::cursorLeft, this, [this] {
        m_statusBar->setCursorPosition(std::nullopt);
        m_workspace->topRuler()->setMarker(std::nullopt);
        m_workspace->leftRuler()->setMarker(std::nullopt);
    });
    connect(m_statusBar, &StatusBar::scaleRequested, canvas, &render::CanvasView::setScaleCentered);
    // Colors: the Colors panel and the canvas (Color Picker) keep each other up to date.
    canvas->setPrimaryColor(toBgra(m_colorsPanel->primaryColor()));
    canvas->setSecondaryColor(toBgra(m_colorsPanel->secondaryColor()));
    // EDIT-17: remember the current palette across restarts (as in the original)
    {
        const QStringList saved = QSettings().value(QStringLiteral("palette/current")).toStringList();
        QVector<QColor> colors;
        for (const QString& name : saved) {
            const QColor c = QColor::fromString(name);
            if (c.isValid()) {
                colors << c;
            }
        }
        if (!colors.isEmpty()) {
            m_colorsPanel->setPalette(colors);
        }
    }
    connect(m_colorsPanel, &ColorsPanel::paletteMenuRequested, this, &MainWindow::showPaletteMenu);
    connect(m_colorsPanel, &ColorsPanel::paletteChanged, this, [this] {
        QStringList names;
        for (const QColor& c : m_colorsPanel->palette()) {
            names << c.name(QColor::HexArgb);
        }
        QSettings().setValue(QStringLiteral("palette/current"), names);
    });
    connect(m_colorsPanel, &ColorsPanel::primaryColorChanged, canvas,
            [canvas](const QColor& c) { canvas->setPrimaryColor(toBgra(c)); });
    connect(m_colorsPanel, &ColorsPanel::secondaryColorChanged, canvas,
            [canvas](const QColor& c) { canvas->setSecondaryColor(toBgra(c)); });
    connect(
        canvas, &render::CanvasView::toolRequested, this,
        [this](const QString& id) { setTool(id.isEmpty() ? m_previousToolId : id); }, Qt::QueuedConnection);
    connect(canvas, &render::CanvasView::primaryColorChanged, m_colorsPanel, [this](core::ColorBgra c) {
        m_colorsPanel->setColors(toQColor(c), m_colorsPanel->secondaryColor());
    });
    connect(canvas, &render::CanvasView::secondaryColorChanged, m_colorsPanel, [this](core::ColorBgra c) {
        m_colorsPanel->setColors(m_colorsPanel->primaryColor(), toQColor(c));
    });
    auto* swap = new QShortcut(QKeySequence(QStringLiteral("X")), this);
    swap->setContext(Qt::ApplicationShortcut);
    connect(swap, &QShortcut::activated, m_colorsPanel, &ColorsPanel::swapColors);

    connect(m_toolsPanel, &ToolsPanel::toolRequested, this, &MainWindow::setTool);
    connect(m_optionsBar, &OptionsBar::toolRequested, this, &MainWindow::setTool);
    connect(m_historyPanel, &HistoryPanel::positionRequested, this, [this](int position) {
        if (m_document) {
            m_document->history().goTo(*m_document, position);
        }
    });
    connect(m_tabs, &ImageTabBar::currentChanged, this, &MainWindow::setCurrentImage);
    connect(m_tabs, &ImageTabBar::closeRequested, this, [this](int index) {
        if (maybeSaveImage(index)) {
            closeImage(index);
        }
    });
    // Ctrl+Tab / Ctrl+Shift+Tab: next / previous image
    for (const auto& [keys, step] : {std::pair{"Ctrl+Tab", 1}, std::pair{"Ctrl+Shift+Tab", -1},
                                     std::pair{"Ctrl+PgDown", 1}, std::pair{"Ctrl+PgUp", -1}}) {
        auto* sc = new QShortcut(QKeySequence(QString::fromLatin1(keys)), this);
        sc->setContext(Qt::ApplicationShortcut);
        connect(sc, &QShortcut::activated, this, [this, delta = step] {
            if (m_images.size() > 1) {
                const int n = int(m_images.size());
                setCurrentImage((currentImageIndex() + delta + n) % n);
            }
        });
    }
    m_actions->setRecentFiles([this] { return recentFiles(); }, [this](const QString& path) { openFile(path); });

    // Tool keys without modifiers; pressing repeatedly cycles through the group.
    std::set<char> keys;
    for (const tools::ToolInfo& info : tools::toolCatalog()) {
        keys.insert(info.shortcutKey);
    }
    for (char key : keys) {
        auto* shortcut = new QShortcut(QKeySequence(QString(QChar::fromLatin1(key))), this);
        shortcut->setContext(Qt::ApplicationShortcut); // also from undocked panels
        connect(shortcut, &QShortcut::activated, this, [this, key] {
            const tools::Tool* current = m_tools.byId(m_toolId.toStdString());
            if (tools::Tool* next = m_tools.nextForKey(key, current)) {
                setTool(QString::fromStdString(next->info().id));
            }
        });
    }

    // Settings: default tool and default toolbar options
    m_appSettings = AppSettings::load();
    QDBusConnection::sessionBus().connect(QStringLiteral("org.freedesktop.portal.Desktop"),
                                          QStringLiteral("/org/freedesktop/portal/desktop"),
                                          QStringLiteral("org.freedesktop.portal.Settings"),
                                          QStringLiteral("SettingChanged"), this,
                                          SLOT(onPortalSettingChanged(QString, QString, QDBusVariant)));
    m_workspace->canvas()->settings() = m_appSettings.toolDefaults;
    applySettings(m_appSettings, false);
    setTool(m_tools.byId(m_appSettings.defaultTool.toStdString()) ? m_appSettings.defaultTool
                                                                   : QStringLiteral("paintbrush"));
    newDocument({800, 600});
    resize(1440, 900);
    setAcceptDrops(true);
}

void MainWindow::applySettings(const AppSettings& settings, bool applyTheme) {
    const bool themeChanged =
        settings.colorScheme != m_appSettings.colorScheme || settings.accent != m_appSettings.accent;
    const bool channelChanged = settings.updateChannel != m_appSettings.updateChannel;
    const bool checkTurnedOn = settings.checkForUpdates.value_or(false) && !m_appSettings.checkForUpdates.value_or(false);
    m_appSettings = settings;
    if (m_updateTimer && m_updateTimer->isActive()) {
        if (channelChanged) {
            m_updater->cancel();
            m_titleBar->setUpdateVersion({});
        }
        if ((channelChanged || checkTurnedOn) && settings.checkForUpdates.value_or(false)) {
            checkForUpdates(settings.updateChannel, true);
        }
    }
    FloatingPanel::setTranslucencyEnabled(settings.translucentWindows);
    FloatingPanel::setAnimationsEnabled(settings.animations);
    if (applyTheme && themeChanged) {
        const ResolvedTheme theme = resolveTheme(settings.colorScheme, settings.accent,
                                                 followsSystem(settings) ? querySystemAppearance() : SystemAppearance{});
        Theme::apply(theme.kind, theme.accent);
        canvas()->setColors(Theme::canvasColors());
    }
    render::CanvasOptions options;
    options.overscroll = settings.overscroll;
    options.autoScroll = settings.autoScroll;
    options.shadow = settings.canvasShadow;
    if (settings.customCanvasColor) {
        options.background = settings.canvasColor;
    }
    options.checkerBrightness = settings.checkerBrightness;
    if (settings.solidTransparency) {
        options.transparencyColor = settings.transparencyColor;
    }
    options.tabletPressure = settings.tabletPressure;
    options.colorManagement = settings.colorManagement;
    canvas()->setOptions(options);
    // Repaint everything (colors, translucent panels)
    for (QWidget* w : QApplication::allWidgets()) {
        w->update();
    }
}

void MainWindow::onPortalSettingChanged(const QString& ns, const QString& key, const QDBusVariant& /*value*/) {
    if (ns != QLatin1String("org.freedesktop.appearance") ||
        (key != QLatin1String("color-scheme") && key != QLatin1String("accent-color"))) {
        return;
    }
    if (!followsSystem(m_appSettings)) {
        return;
    }
    const ResolvedTheme theme = resolveTheme(m_appSettings.colorScheme, m_appSettings.accent, querySystemAppearance());
    Theme::apply(theme.kind, theme.accent);
    canvas()->setColors(Theme::canvasColors());
    for (QWidget* w : QApplication::allWidgets()) {
        w->update();
    }
}

void MainWindow::offerPluginNotices() {
    if (!m_plugins) {
        return;
    }
    QStringList crashed;
    QStringList expiring;
    for (const plugins::PluginRecord& record : m_plugins->plugins()) {
        if (record.status == plugins::PluginRecord::Status::DisabledAfterCrash &&
            plugins::PluginManager::takeRemovalNotice(record.id, QStringLiteral("#crash"))) {
            crashed << record.name;
        }
        for (const plugins::DeprecatedUse& use : record.deprecated) {
            if (use.releasesLeft == 1 && plugins::PluginManager::takeRemovalNotice(record.id, use.name)) {
                expiring << tx("%1 uses %2").arg(record.name, use.name);
            }
        }
    }
    if (crashed.isEmpty() && expiring.isEmpty()) {
        return;
    }
    QStringList text;
    if (!crashed.isEmpty()) {
        text << tx("%1 closed unexpectedly while these plugins were running, so they were turned off: %2.")
                    .arg(QString::fromUtf8(build::kProjectName), crashed.join(QStringLiteral(", ")));
    }
    if (!expiring.isEmpty()) {
        text << tx("These plugins use functions that can be removed after the next stable release, after which they would stop working until their authors update them: %1.")
                    .arg(expiring.join(QStringLiteral("; ")));
    }
    if (showMessage(this, tx("Plugins"), text.join(QStringLiteral("\n\n")), {tx("Open Settings"), tx("Close")}, 0) == 0) {
        showSettings(7);
    }
}

void MainWindow::startUpdateChecks() {
    if (installKind() == InstallKind::OwnBuild || Updater::manifestFolder(m_appSettings.updateChannel).isEmpty()) {
        return;
    }
    if (!m_appSettings.checkForUpdates) {
        // Asks once before the program goes online for the first time.
        const QString name = QString::fromUtf8(build::kProjectName);
        const int choice = showMessage(
            this, tx("Look for updates?"),
            tx("%1 can tell you when a new version is out. For that it downloads a small file from GitHub at every start and once a day; nothing about you or your images is sent.\n\nYou can change this at any time in Settings ▸ Updates.")
                .arg(name),
            {tx("Look for Updates"), tx("Don't Look")}, 0);
        if (choice < 0) {
            return; // closed without an answer: ask again at the next start
        }
        AppSettings settings = m_appSettings;
        settings.checkForUpdates = choice == 0;
        settings.save();
        applySettings(settings, false);
    }
    m_updateTimer->start();
    if (*m_appSettings.checkForUpdates) {
        checkForUpdates(m_appSettings.updateChannel, false);
    }
}

void MainWindow::checkForUpdates(UpdateChannel channel, bool manual) {
    checkPluginUpdates(manual);
    if (m_updater->busy()) {
        return;
    }
    m_manualUpdateCheck = manual;
    m_updater->check(channel);
}

void MainWindow::checkPluginUpdates(bool manual) {
    if (!m_plugins || m_pluginUpdateCheck) {
        return;
    }
    m_pluginUpdateCheck = true;
    QPointer<MainWindow> self(this);
    m_pluginSources->checkUpdates(*m_plugins, [self, manual](PluginCheck check) {
        if (!self) {
            return;
        }
        self->m_pluginUpdateCheck = false;
        self->m_pluginUpdates = std::move(check.updates);
        auto nameOf = [&self](const QString& id) {
            for (const plugins::PluginRecord& record : self->m_plugins->plugins()) {
                if (record.id == id) {
                    return record.name;
                }
            }
            return id;
        };
        // A withdrawn plugin is not loaded at the next start; say so right away, every time.
        if (!check.newlyBlocked.empty()) {
            QStringList lines;
            for (const auto& [id, reason] : check.newlyBlocked) {
                lines << tx("%1: %2").arg(nameOf(id), reason);
            }
            if (showMessage(self, tx("Plugin Withdrawn"),
                            tx("A catalog withdrew plugins you have installed. They are no longer loaded from the next start; restart %1 to stop them now.\n\n%2")
                                .arg(QString::fromUtf8(build::kProjectName), lines.join(u'\n')),
                            {tx("Open Settings"), tx("Close")}, 0) == 0) {
                self->showSettings(7);
            }
            return;
        }
        // A notice once per version, unless the user asked or is busy with a dialog.
        QSettings settings;
        QStringList names;
        for (const auto& [id, update] : self->m_pluginUpdates) {
            const QString key = QStringLiteral("plugins/notifiedUpdates/%1").arg(id);
            if (settings.value(key).toString() == update.version) {
                continue;
            }
            settings.setValue(key, update.version);
            for (const plugins::PluginRecord& record : self->m_plugins->plugins()) {
                if (record.id == id) {
                    names << tx("%1 %2 (you have %3)").arg(record.name, update.version, record.version);
                }
            }
        }
        if (names.isEmpty() || manual || QApplication::activeModalWidget()) {
            return;
        }
        if (showMessage(self, tx("Plugin Updates"),
                        tx("New versions of plugins are out:\n\n%1").arg(names.join(u'\n')),
                        {tx("Open Settings"), tx("Close")}, 0) == 0) {
            self->showSettings(7);
        }
    });
}

void MainWindow::showUpdate() {
    if (!m_updater->available()) {
        return;
    }
    const QString appImage = installKind() == InstallKind::AppImage ? qEnvironmentVariable("APPIMAGE") : QString();
    UpdateDialog dialog(*m_updater, appImage, this);
    if (dialog.exec() == UpdateDialog::kRestart) {
        m_restartRequested = true;
        close(); // asks about unsaved images first
        if (isVisible()) {
            m_restartRequested = false; // canceled
        }
    }
}

void MainWindow::showSettings(int page) {
    SettingsDialog::Hooks hooks;
    hooks.apply = [this](const AppSettings& s) { applySettings(s, true); };
    hooks.currentToolSettings = [this] { return canvas()->settings(); };
    hooks.currentTool = [this] { return m_toolId; };
    hooks.displayProfile = [this] { return m_displayProfile; };
    hooks.imageProfile = [this] {
        const core::Document* doc = document();
        if (!doc || doc->metadata().iccProfile.empty()) {
            return QString();
        }
        const QString name = QString::fromStdString(core::iccDescription(doc->metadata().iccProfile));
        return name.isEmpty() ? tx("(unnamed)") : name;
    };
    hooks.updater = m_updater;
    hooks.plugins = m_plugins;
    hooks.pluginSources = m_pluginSources;
    hooks.pluginUpdates = m_pluginUpdates;
    if (m_plugins) {
        for (const plugins::Page& extra : m_plugins->contributions().settingsPages) {
            hooks.pluginPages.push_back({extra.id, extra.title, extra.icon, [build = extra.build, user = extra.user](QWidget* parent) {
                                             return buildPluginContent(build, user, parent);
                                         }});
        }
    }
    hooks.checkForUpdates = [this](UpdateChannel channel) { checkForUpdates(channel, true); };
    // The update dialog opens after the settings have closed (it may restart the program).
    SettingsDialog* settingsDialog = nullptr;
    hooks.showUpdate = [this, &settingsDialog] {
        if (settingsDialog) {
            settingsDialog->done(QDialog::Accepted);
        }
        QTimer::singleShot(0, this, &MainWindow::showUpdate);
    };
    SettingsDialog dialog(m_appSettings, std::move(hooks), this);
    settingsDialog = &dialog;
    dialog.setPage(page);
    dialog.exec();
}

MainWindow::~MainWindow() {
    if (PluginBridge::window == this) {
        PluginBridge::window = nullptr;
        tools::setExtraTools({});
    }
    if (m_options.clientSideDecorations) {
        qApp->removeEventFilter(this);
        if (m_resizeCursor) {
            QGuiApplication::restoreOverrideCursor();
        }
    }
    m_workspace->canvas()->setDocument(nullptr);
    for (const auto& image : m_images) {
        image->document->removeListener(image->listenerId);
        image->document->history().setListener({});
    }
}

render::CanvasView* MainWindow::canvas() const { return m_workspace->canvas(); }

void MainWindow::bindActions() {
    ActionCatalog& a = *m_actions;
    a.bind(QStringLiteral("FILE-01"), [this] { showNewImageDialog(); });
    a.bind(QStringLiteral("FILE-02"), [this] { showOpenDialog(); });
    a.bind(QStringLiteral("FILE-05"), [this] { save(); });
    a.bind(QStringLiteral("FILE-06"), [this] { saveAs(); });
    a.bind(QStringLiteral("FILE-09"), [this] {
        if (maybeSave()) {
            closeDocument();
        }
    });
    a.bind(QStringLiteral("FILE-07"), [this] { saveAll(); });
    a.bind(QStringLiteral("WIN-SETTINGS"), [this] { showSettings(); });
    a.bind(QStringLiteral("VIEW-09"), [this] {
        const bool full = m_actions->action(QStringLiteral("VIEW-09"))->isChecked();
        if (full) {
            showFullScreen();
        } else {
            showNormal();
        }
    });
    a.bind(QStringLiteral("FILE-08"), [this] {
        if (m_document) {
            canvas()->commitTool();
            printDocument(this, *m_document, documentName());
        }
    });
    a.bind(QStringLiteral("FILE-04"), [this] {
        if (const auto image = scanImage(this)) {
            addDocument(core::documentFromImage(toBuffer(*image)), QString(), QString());
        }
    });
    a.bind(QStringLiteral("FILE-10"), [this] { closeAll(); });
    a.bind(QStringLiteral("FILE-03-CLEAR"), [this] {
        QSettings().remove(QStringLiteral("recent/files"));
        updateActionStates();
    });
    a.bind(QStringLiteral("FILE-11"), [this] { close(); });
    a.bind(QStringLiteral("EDIT-01"), [this] {
        if (m_document && m_document->history().canUndo()) {
            m_document->undo();
        }
    });
    a.bind(QStringLiteral("EDIT-02"), [this] {
        if (m_document && m_document->history().canRedo()) {
            m_document->redo();
        }
    });
    a.bind(QStringLiteral("EDIT-03"), [this] { cutToClipboard(); });
    a.bind(QStringLiteral("EDIT-04"), [this] { copyToClipboard(false); });
    a.bind(QStringLiteral("EDIT-05"), [this] { copyToClipboard(true); });
    a.bind(QStringLiteral("EDIT-06"), [this] { copySelectionOutline(); });
    a.bind(QStringLiteral("EDIT-07"), [this] { paste(PasteTarget::Layer); });
    a.bind(QStringLiteral("EDIT-08"), [this] { paste(PasteTarget::NewLayer); });
    a.bind(QStringLiteral("EDIT-09"), [this] { paste(PasteTarget::NewImage); });
    const std::pair<const char*, core::SelectionMode> pasteModes[] = {
        {"EDIT-10-REPLACE", core::SelectionMode::Replace},     {"EDIT-10-UNION", core::SelectionMode::Union},
        {"EDIT-10-EXCLUDE", core::SelectionMode::Exclude},     {"EDIT-10-INTERSECT", core::SelectionMode::Intersect},
        {"EDIT-10-XOR", core::SelectionMode::Xor}};
    for (const auto& [id, mode] : pasteModes) {
        a.bind(QString::fromLatin1(id), [this, selectionMode = mode] { pasteSelectionOutline(int(selectionMode)); });
    }
    connect(QApplication::clipboard(), &QClipboard::dataChanged, this, [this] { updateActionStates(); });
    a.bind(QStringLiteral("EDIT-11"), [this] { core::selectAll(*m_document); });
    a.bind(QStringLiteral("EDIT-12"), [this] { core::deselect(*m_document); });
    a.bind(QStringLiteral("EDIT-13"), [this] { core::eraseSelection(*m_document); });
    a.bind(QStringLiteral("EDIT-14"), [this] { core::fillSelection(*m_document, canvas()->primaryColor()); });
    a.bind(QStringLiteral("EDIT-15"), [this] { core::invertSelection(*m_document); });
    a.bind(QStringLiteral("IMG-01"), [this] {
        if (core::cropToSelection(*m_document)) {
            canvas()->fitIfLarger();
        }
    });
    a.bind(QStringLiteral("VIEW-04"), [this] {
        const core::Rect b = m_document->selection().bounds();
        canvas()->zoomToRect({double(b.x), double(b.y), double(b.width), double(b.height)});
    });
    a.bind(QStringLiteral("EDIT-17-SAVE"), [this] { savePaletteAs(); });
    a.bind(QStringLiteral("EDIT-17-RESET"), [this] { m_colorsPanel->setPalette(defaultPalette()); });
    a.bind(QStringLiteral("EDIT-17-FOLDER"), [] {
        QDesktopServices::openUrl(QUrl::fromLocalFile(paletteFolder()));
    });
    a.bind(QStringLiteral("VIEW-01"), [this] { canvas()->zoomIn(); });
    a.bind(QStringLiteral("VIEW-02"), [this] { canvas()->zoomOut(); });
    a.bind(QStringLiteral("VIEW-03"), [this] { canvas()->fitToWindow(); });
    a.bind(QStringLiteral("VIEW-05"), [this] { canvas()->actualSize(); });
    a.bind(QStringLiteral("VIEW-07"), [this] {
        const bool on = m_actions->action(QStringLiteral("VIEW-07"))->isChecked();
        m_workspace->setRulersVisible(on);
        QSettings().setValue(QStringLiteral("view/rulers"), on);
    });
    a.bind(QStringLiteral("VIEW-08-PX"), [this] { setUnit(0); });
    a.bind(QStringLiteral("VIEW-08-IN"), [this] { setUnit(1); });
    a.bind(QStringLiteral("VIEW-08-CM"), [this] { setUnit(2); });
    {
        auto* units = new QActionGroup(this);
        for (const char* id : {"VIEW-08-PX", "VIEW-08-IN", "VIEW-08-CM"}) {
            units->addAction(a.action(QString::fromLatin1(id)));
        }
        const QSettings settings;
        const bool rulers = settings.value(QStringLiteral("view/rulers"), false).toBool(); // original: off ⚠︎
        a.action(QStringLiteral("VIEW-07"))->setChecked(rulers);
        m_workspace->setRulersVisible(rulers);
        setUnit(std::clamp(settings.value(QStringLiteral("view/unit"), 0).toInt(), 0, 2));
    }
    a.bind(QStringLiteral("VIEW-06"),
           [this] { canvas()->setPixelGridVisible(m_actions->action(QStringLiteral("VIEW-06"))->isChecked()); });
    a.bind(QStringLiteral("IMG-10"), [this] {
        if (m_document) {
            core::flattenDocument(*m_document);
        }
    });
    // Image menu (IMG-03 … IMG-11)
    auto imageOp = [this](auto&& op) {
        return [this, op] {
            if (m_document && op(*m_document)) {
                canvas()->fitIfLarger();
            }
        };
    };
    a.bind(QStringLiteral("IMG-03"), [this] { showResizeDialog(); });
    a.bind(QStringLiteral("IMG-04"), [this] { showCanvasSizeDialog(); });
    a.bind(QStringLiteral("IMG-05"),
           imageOp([](core::Document& d) { return core::flipImage(d, core::FlipDirection::Horizontal); }));
    a.bind(QStringLiteral("IMG-06"),
           imageOp([](core::Document& d) { return core::flipImage(d, core::FlipDirection::Vertical); }));
    a.bind(QStringLiteral("IMG-07"), imageOp([](core::Document& d) { return core::rotateImage(d, 1); }));
    a.bind(QStringLiteral("IMG-08"), imageOp([](core::Document& d) { return core::rotateImage(d, 3); }));
    a.bind(QStringLiteral("IMG-09"), imageOp([](core::Document& d) { return core::rotateImage(d, 2); }));
    // Layers menu (LAY-01 … LAY-11)
    auto layerOp = [this](auto&& op) {
        return [this, op] {
            if (m_document) {
                op(*m_document);
            }
        };
    };
    a.bind(QStringLiteral("LAY-01"), layerOp([](core::Document& d) { core::addNewLayer(d); }));
    a.bind(QStringLiteral("LAY-02"), layerOp([](core::Document& d) { core::deleteLayer(d); }));
    a.bind(QStringLiteral("LAY-03"), layerOp([](core::Document& d) { core::duplicateLayer(d); }));
    a.bind(QStringLiteral("LAY-04"), layerOp([](core::Document& d) { core::mergeLayerDown(d); }));
    a.bind(QStringLiteral("LAY-05"), [this] { importLayerFromFile(); });
    a.bind(QStringLiteral("LAY-06"),
           layerOp([](core::Document& d) { core::flipLayer(d, core::FlipDirection::Horizontal); }));
    a.bind(QStringLiteral("LAY-07"),
           layerOp([](core::Document& d) { core::flipLayer(d, core::FlipDirection::Vertical); }));
    // Adjustments and effects (phase 5)
    for (const auto& fx : effects::EffectRegistry::builtin().all()) {
        const effects::Effect* effect = fx.get();
        a.bind(QString::fromStdString(effect->info().inventoryId), [this, effect] { runEffect(*effect, false); });
    }
    if (m_plugins) {
        for (const auto& fx : m_plugins->contributions().effects) {
            const effects::Effect* effect = fx.get();
            a.bind(QString::fromStdString(effect->info().inventoryId), [this, effect] { runEffect(*effect, false); });
        }
        for (const plugins::Command& c : m_plugins->contributions().commands) {
            const plugins::Command* command = &c;
            a.bind(c.id, [this, command] {
                crash::recordAction(QStringLiteral("plugin command %1").arg(command->id));
                if (m_document) {
                    canvas()->commitTool();
                }
                command->trigger();
                updateActionStates();
            });
        }
    }
    a.bind(QStringLiteral("FX-MISC-01"), [this] {
        if (const effects::Effect* effect = lastEffect()) {
            runEffect(*effect, true);
        }
    });
    a.bind(QStringLiteral("LAY-08"), [this] {
        if (!m_document) {
            return;
        }
        canvas()->commitTool();
        RotateZoomDialog dialog(*m_document, this);
        if (dialog.exec() == QDialog::Accepted) {
            dialog.commit();
        }
    });
    a.bind(QStringLiteral("LAY-09"), [this] {
        if (m_document) {
            showLayerProperties(m_document->activeLayerIndex());
        }
    });
    a.bind(QStringLiteral("LAY-10"), layerOp([](core::Document& d) { core::moveLayer(d, 1); }));
    a.bind(QStringLiteral("LAY-11"), layerOp([](core::Document& d) { core::moveLayer(d, -1); }));
    a.bind(QStringLiteral("LAY-18"), layerOp([](core::Document& d) { core::moveLayerTo(d, d.layerCount() - 1); }));
    a.bind(QStringLiteral("LAY-19"), layerOp([](core::Document& d) { core::moveLayerTo(d, 0); }));
    a.bind(QStringLiteral("LAY-13"), layerOp([](core::Document& d) { core::rotateLayer180(d); }));
    a.bind(QStringLiteral("LAY-12"), layerOp([](core::Document& d) {
        // Like the eye icon: history step "Layer Visibility"
        core::LayerProperties p = core::layerProperties(d.layer(d.activeLayerIndex()));
        p.visible = !p.visible;
        core::commitLayerProperties(d, d.activeLayerIndex(), p);
    }));
    // Go to layer: only changes the active layer (no history step)
    auto goToLayer = [this](auto&& target) {
        return [this, target] {
            if (m_document) {
                const int index = std::clamp(target(*m_document), 0, m_document->layerCount() - 1);
                m_document->setActiveLayerIndex(index);
            }
        };
    };
    a.bind(QStringLiteral("LAY-14"), goToLayer([](const core::Document& d) { return d.layerCount() - 1; }));
    a.bind(QStringLiteral("LAY-15"), goToLayer([](const core::Document& d) { return d.activeLayerIndex() + 1; }));
    a.bind(QStringLiteral("LAY-16"), goToLayer([](const core::Document& d) { return d.activeLayerIndex() - 1; }));
    a.bind(QStringLiteral("LAY-17"), goToLayer([](const core::Document&) { return 0; }));
    a.bind(QStringLiteral("IMG-11"), [this] { showColorProfileDialog(); });
    connect(m_layersPanel, &LayersPanel::layerActivated, this, [this](int i) {
        if (m_document && i != m_document->activeLayerIndex()) {
            m_document->setActiveLayerIndex(i);
        }
    });
    connect(m_layersPanel, &LayersPanel::visibilityToggled, this, [this](int i) {
        if (m_document) {
            core::LayerProperties p = core::layerProperties(m_document->layer(i));
            p.visible = !p.visible;
            core::commitLayerProperties(*m_document, i, p);
            // Setting: after hiding, select the next visible layer (below, otherwise
            // above ⚠︎ order not verified against the original)
            if (!p.visible && m_appSettings.autoSelectNextLayer && i == m_document->activeLayerIndex()) {
                for (int k = i - 1; k >= 0; --k) {
                    if (m_document->layer(k).visible) {
                        m_document->setActiveLayerIndex(k);
                        return;
                    }
                }
                for (int k = i + 1; k < m_document->layerCount(); ++k) {
                    if (m_document->layer(k).visible) {
                        m_document->setActiveLayerIndex(k);
                        return;
                    }
                }
            }
        }
    });
    connect(m_layersPanel, &LayersPanel::propertiesRequested, this, [this](int i) { showLayerProperties(i); });
    const std::pair<const char*, FloatingPanel*> panels[] = {
        {"WIN-TOOLS", m_toolsPanel}, {"WIN-HIST", m_historyPanel}, {"WIN-LAYERS", m_layersPanel}, {"WIN-COLORS", m_colorsPanel}};
    for (const auto& [id, panel] : panels) {
        const QString sid = QString::fromLatin1(id);
        FloatingPanel* p = panel;
        a.action(sid)->setChecked(true);
        a.bind(sid, [this, sid, p] { togglePanel(sid, p, m_actions->action(sid)->isChecked()); });
        connect(p, &FloatingPanel::closeRequested, this, [this, sid, p] { togglePanel(sid, p, false); });
        connect(p, &FloatingPanel::detachRequested, this, [this, sid](bool on) { setPanelDetached(sid, on); });
    }
    for (const auto& [id, panel] : m_pluginPanels) {
        const QString sid = id;
        FloatingPanel* p = panel;
        a.bind(sid, [this, sid, p] { togglePanel(sid, p, m_actions->action(sid)->isChecked()); });
        connect(p, &FloatingPanel::closeRequested, this, [this, sid, p] { togglePanel(sid, p, false); });
        connect(p, &FloatingPanel::detachRequested, this, [this, sid](bool on) { setPanelDetached(sid, on); });
        connect(p, &FloatingPanel::geometryChangedByUser, this, [this, sid, p] {
            if (p->isDetached() && !m_followingMove) {
                m_panelOffsets[sid] = p->pos() - pos();
            }
        });
    }
    a.bind(QStringLiteral("WIN-RESET"), [this] { resetPanels(); });
    for (const auto& [id, panel] : panels) {
        const QString key = QString::fromLatin1(id);
        connect(panel, &FloatingPanel::geometryChangedByUser, this, [this, key, p = panel] {
            if (p->isDetached() && !m_followingMove) {
                m_panelOffsets[key] = p->pos() - pos();
            }
        });
    }
    a.bind(QStringLiteral("DLG-ABOUT"), [this] {
        AboutDialog dialog(this);
        if (dialog.exec() == AboutDialog::kShowNews) {
            WhatsNewDialog(this).exec();
        }
    });
    a.bind(QStringLiteral("HELP-NEWS"), [this] { WhatsNewDialog(this).exec(); });
}

QList<std::pair<QString, FloatingPanel*>> MainWindow::panels() const {
    return QList<std::pair<QString, FloatingPanel*>>{{QStringLiteral("WIN-TOOLS"), m_toolsPanel},
                                                     {QStringLiteral("WIN-HIST"), m_historyPanel},
                                                     {QStringLiteral("WIN-LAYERS"), m_layersPanel},
                                                     {QStringLiteral("WIN-COLORS"), m_colorsPanel}} +
           m_pluginPanels;
}

void MainWindow::setPanelDetached(const QString& key, bool detached) {
    FloatingPanel* panel = nullptr;
    for (const auto& [k, p] : panels()) {
        panel = k == key ? p : panel;
    }
    if (!panel) {
        return;
    }
    if (panel->isDetached() != detached) {
        panel->setDetached(detached);
        // Detached: at the last chosen spot relative to the main window (no effect on Wayland),
        // otherwise where it was docked.
        if (detached && m_panelOffsets.contains(key)) {
            panel->move(pos() + m_panelOffsets.value(key));
        } else if (detached) {
            m_panelOffsets[key] = panel->pos() - pos();
        }
    }
    m_workspace->updatePanelShadows();
    QSettings().setValue(QStringLiteral("panels/%1/detached").arg(key), detached);
}

void MainWindow::resetPanels() {
    m_panelOffsets.clear();
    QSettings settings;
    for (const auto& [key, panel] : panels()) {
        settings.remove(QStringLiteral("panels/%1/offset").arg(key));
        setPanelDetached(key, false);
        togglePanel(key, panel, !key.startsWith(QLatin1String("plugin:")) || panel->isVisible());
    }
}

void MainWindow::loadPanelOffsets() {
    QSettings settings;
    for (const auto& [key, panel] : panels()) {
        const QVariant v = settings.value(QStringLiteral("panels/%1/offset").arg(key));
        if (v.isValid()) {
            m_panelOffsets[key] = v.toPoint();
        }
    }
}

void MainWindow::savePanelOffsets() const {
    QSettings settings;
    for (auto it = m_panelOffsets.cbegin(); it != m_panelOffsets.cend(); ++it) {
        settings.setValue(QStringLiteral("panels/%1/offset").arg(it.key()), it.value());
    }
}

void MainWindow::moveEvent(QMoveEvent* event) {
    QWidget::moveEvent(event);
    // Undocked panels move along with the main window (X11; Wayland reports no position).
    const QPoint delta = event->pos() - event->oldPos();
    if (delta.isNull() || !m_shown) {
        return;
    }
    m_followingMove = true;
    for (const auto& [key, panel] : panels()) {
        if (panel->isDetached() && m_panelOffsets.contains(key)) {
            panel->move(event->pos() + m_panelOffsets.value(key));
        }
    }
    m_followingMove = false;
}

void MainWindow::togglePanel(const QString& actionId, FloatingPanel* panel, bool visible) {
    m_actions->action(actionId)->setChecked(visible);
    if (visible && panel->isDetached()) {
        setPanelDetached(actionId, false); // showing it brings the panel to its fixed position
    }
    panel->setVisible(visible);
    if (visible) {
        panel->placeInParent();
        panel->raise();
    }
    m_workspace->updatePanelShadows();
}

void MainWindow::setTool(const QString& id) {
    tools::Tool* tool = m_tools.byId(id.toStdString());
    if (!tool) {
        return;
    }
    crash::recordAction(QStringLiteral("tool %1").arg(id));
    if (id != m_toolId && !m_toolId.isEmpty()) {
        m_previousToolId = m_toolId;
    }
    m_toolId = id;
    canvas()->setTool(tool);
    const tools::ToolInfo info = tool->info();
    m_toolsPanel->setCurrentTool(id);
    m_optionsBar->setTool(info);
    m_statusBar->setToolHint(QString::fromStdString(info.iconName), tx(info.statusHint));
    pluginEvent(ZEN_EVENT_TOOL_CHANGED, m_document, id);
}

// --- Document ---------------------------------------------------------------------------------

void MainWindow::newDocument(core::Size size, double dpi) {
    auto document = core::Document::createBlank(size);
    document->setDpi(dpi, dpi);
    addDocument(std::move(document), QString(), QString());
}

void MainWindow::addDocument(std::unique_ptr<core::Document> document, const QString& path, const QString& typeId) {
    auto image = std::make_unique<OpenImage>();
    image->document = std::move(document);
    image->path = path;
    image->typeId = typeId;
    image->recoveryKey = m_nextRecoveryKey++;
    core::Document* d = image->document.get();
    OpenImage* raw = image.get();
    image->listenerId = d->addListener([this, d, raw](const core::DocumentChange& c) {
        scheduleAutosave(*raw);
        if (d == m_document) {
            onDocumentChanged(c);
        } else if (ImageTab* tab = m_tabs->tab(indexOf(d))) {
            tab->scheduleThumbnailUpdate();
        }
    });
    d->history().setListener([this, d, raw] {
        // SHELL-16: history steps with image size and layer count for crash reports
        const core::History& h = d->history();
        crash::recordAction(QStringLiteral("history %1/%2 %3 (%4x%5, %6 layers)")
                                .arg(h.position())
                                .arg(h.count())
                                .arg(QString::fromStdString(h.position() > 0 ? h.item(h.position() - 1).name() : h.baseName()))
                                .arg(d->size().width)
                                .arg(d->size().height)
                                .arg(d->layerCount()));
        scheduleAutosave(*raw);
        if (d == m_document) {
            onHistoryChanged();
        } else {
            updateTab(indexOf(d));
        }
    });
    m_images.push_back(std::move(image));
    m_tabs->addTab(d, QString(), false);
    updateTab(int(m_images.size()) - 1);
    pluginEvent(ZEN_EVENT_DOCUMENT_OPENED, d);
    setCurrentImage(int(m_images.size()) - 1);
}

int MainWindow::currentImageIndex() const { return indexOf(m_document); }

int MainWindow::indexOf(const core::Document* document) const {
    for (std::size_t i = 0; i < m_images.size(); ++i) {
        if (m_images[i]->document.get() == document) {
            return int(i);
        }
    }
    return -1;
}

void MainWindow::setCurrentImage(int index) {
    OpenImage* next = (index >= 0 && index < int(m_images.size())) ? m_images[std::size_t(index)].get() : nullptr;
    if (next == m_current) {
        m_tabs->setCurrentIndex(index);
        return;
    }
    if (m_current) {
        canvas()->commitTool();
        const render::CanvasView::ViewState view = canvas()->viewState();
        m_current->viewScale = view.scale;
        m_current->viewCenter = view.center;
    }
    m_current = next;
    m_document = next ? next->document.get() : nullptr;
    canvas()->setDocument(m_document);
    m_historyPanel->setDocument(m_document);
    m_layersPanel->setDocument(m_document);
    m_tabs->setVisible(!m_images.empty());
    m_tabs->setCurrentIndex(index);
    if (next) {
        canvas()->setViewState({next->viewScale, next->viewCenter});
    }
    m_statusBar->setZoomEnabled(m_document != nullptr);
    m_statusBar->setScale(canvas()->scale());
    updateUnits();
    updateSelectionStatus();
    updateTitle();
    updateActionStates();
    pluginEvent(ZEN_EVENT_DOCUMENT_ACTIVATED, m_document);
}

void MainWindow::closeImage(int index) {
    if (index < 0 || index >= int(m_images.size())) {
        return;
    }
    const bool wasCurrent = m_images[std::size_t(index)].get() == m_current;
    if (wasCurrent) {
        // Switch away first so the canvas and panels release the document.
        const int fallback = index + 1 < int(m_images.size()) ? index + 1 : index - 1;
        setCurrentImage(fallback);
    }
    pluginEvent(ZEN_EVENT_DOCUMENT_CLOSED, m_images[std::size_t(index)]->document.get());
    std::unique_ptr<OpenImage> image = std::move(m_images[std::size_t(index)]);
    m_images.erase(m_images.begin() + index);
    m_tabs->removeTab(index);
    image->document->removeListener(image->listenerId);
    image->document->history().setListener({});
    if (m_recovery) {
        m_recovery->remove(image->recoveryKey);
    }
    m_tabs->setCurrentIndex(currentImageIndex());
    m_tabs->setVisible(!m_images.empty());
    updateActionStates();
}

void MainWindow::closeDocument() { closeImage(currentImageIndex()); }

// --- Crash recovery (SHELL-13) -----------------------------------------------------------------

void MainWindow::scheduleAutosave(OpenImage& image) {
    image.recoveryPending = true;
    if (m_recovery && m_recovery->isActive() && !m_autosaveTimer->isActive()) {
        m_autosaveTimer->start(kAutosaveDelayMs);
    }
}

void MainWindow::autosaveNow() {
    const io::FileType* pdn = m_fileTypes.byId("pdn");
    if (!m_recovery || !m_recovery->isActive() || !pdn) {
        return;
    }
    if (QGuiApplication::mouseButtons() != Qt::NoButton) {
        m_autosaveTimer->start(2000); // not in the middle of a brush stroke
        return;
    }
    bool retry = false;
    for (const auto& image : m_images) {
        if (!image->recoveryPending) {
            continue;
        }
        image->recoveryPending = false;
        if (!image->document->isModified()) {
            m_recovery->remove(image->recoveryKey); // back to the saved state
        } else if (!m_recovery->save(image->recoveryKey, *image->document, *pdn, image->path, image->typeId,
                                     imageName(*image))) {
            image->recoveryPending = retry = true;
        }
    }
    if (retry) {
        m_autosaveTimer->start(kAutosaveDelayMs);
    }
}

bool MainWindow::restoreImage(const RecoveryEntry& entry) {
    const io::FileType* pdn = m_fileTypes.byId("pdn");
    try {
        auto document = pdn->load(io::readFile(toFsPath(entry.file)));
        document->history().setDirty(); // unsaved: Save writes to the original file
        const bool replacePristine = m_images.size() == 1 && m_images.front()->path.isEmpty() &&
                                     !m_images.front()->document->isModified() &&
                                     m_images.front()->document->history().count() == 0;
        const QString typeId = entry.typeId.isEmpty() ? QStringLiteral("pdn") : entry.typeId;
        addDocument(std::move(document), entry.originalPath, typeId);
        if (replacePristine) {
            closeImage(0);
        }
        scheduleAutosave(*m_current);
        return true;
    } catch (const std::exception& e) {
        showError(this, tx("Image could not be recovered"),
                  QStringLiteral("“%1”: %2").arg(entry.name, tx(e.what())));
        return false;
    }
}

void MainWindow::offerRecovery() {
    if (!m_recovery) {
        return;
    }
    const QList<RecoveryEntry> entries = m_recovery->orphans();
    if (entries.isEmpty()) {
        return;
    }
    QStringList lines;
    for (const RecoveryEntry& e : entries) {
        const QString when = QLocale().toString(e.savedAt.toLocalTime(), QLocale::ShortFormat);
        lines << (e.originalPath.isEmpty() ? tx("• %1 (never saved), as of %2").arg(e.name, when)
                                           : tx("• %1, as of %2\n   %3").arg(e.name, when, e.originalPath));
    }
    const QString intro = entries.size() == 1
                              ? tx("%1 did not shut down properly. This image had unsaved changes and can be recovered:")
                              : tx("%1 did not shut down properly. These images had unsaved changes and can be recovered:");
    const int choice = showMessage(this, tx("Recover images?"),
                                   intro.arg(QString::fromUtf8(build::kProjectName)) + QStringLiteral("\n\n") +
                                       lines.join(u'\n'),
                                   {tx("Restore"), tx("Discard"), tx("Later")}, 0);
    if (choice == 0) {
        for (const RecoveryEntry& e : entries) {
            restoreImage(e);
        }
        autosaveNow(); // back up in this session first, then remove the old files
    }
    if (choice == 0 || choice == 1) {
        for (const RecoveryEntry& e : entries) {
            RecoveryStore::discard(e);
        }
    }
}

// --- Clipboard --------------------------------------------------------------------------------

void MainWindow::copyToClipboard(bool merged) {
    if (!m_document) {
        return;
    }
    canvas()->commitTool();
    const auto copied = core::copyPixels(*m_document, merged);
    if (!copied) {
        return;
    }
    auto* mime = new QMimeData;
    mime->setImageData(toQImage(copied->image));
    // Include the outline so "Paste Selection" also works after "Copy" ⚠︎.
    const core::Selection outline = m_document->selection().isEmpty() ? core::Selection::all(m_document->size())
                                                                      : m_document->selection();
    const auto bytes = core::serializeSelection(outline);
    mime->setData(QString::fromLatin1(kSelectionMime),
                  QByteArray(reinterpret_cast<const char*>(bytes.data()), qsizetype(bytes.size())));
    QApplication::clipboard()->setMimeData(mime);
}

void MainWindow::cutToClipboard() {
    if (!m_document) {
        return;
    }
    copyToClipboard(false);
    core::cutPixels(*m_document);
}

void MainWindow::copySelectionOutline() {
    if (!m_document || m_document->selection().isEmpty()) {
        return;
    }
    const auto bytes = core::serializeSelection(m_document->selection());
    auto* mime = new QMimeData;
    mime->setData(QString::fromLatin1(kSelectionMime),
                  QByteArray(reinterpret_cast<const char*>(bytes.data()), qsizetype(bytes.size())));
    QApplication::clipboard()->setMimeData(mime);
}

void MainWindow::pasteSelectionOutline(int mode) {
    const QMimeData* mime = QApplication::clipboard()->mimeData();
    if (!m_document || !mime || !mime->hasFormat(QString::fromLatin1(kSelectionMime))) {
        return;
    }
    const QByteArray raw = mime->data(QString::fromLatin1(kSelectionMime));
    const auto selection =
        core::deserializeSelection(std::vector<std::uint8_t>(raw.begin(), raw.end()));
    if (selection) {
        canvas()->commitTool();
        core::pasteSelection(*m_document, *selection, core::SelectionMode(mode));
    }
}

QString MainWindow::clipboardImageFile() const {
    // LNX-04: image file copied in the file manager (text/uri-list) ⚠︎
    const QMimeData* mime = QApplication::clipboard()->mimeData();
    if (!mime || mime->hasImage() || !mime->hasUrls()) {
        return {};
    }
    for (const QUrl& url : mime->urls()) {
        if (url.isLocalFile() && m_fileTypes.byExtension(QFileInfo(url.toLocalFile()).suffix().toLower().toStdString())) {
            return url.toLocalFile();
        }
    }
    return {};
}

bool MainWindow::clipboardHasImage() const {
    const QMimeData* mime = QApplication::clipboard()->mimeData();
    return mime && (mime->hasImage() || !clipboardImageFile().isEmpty());
}

void MainWindow::paste(PasteTarget target) {
    core::ImageBuffer image;
    const QImage clip = QApplication::clipboard()->image();
    if (!clip.isNull()) {
        image = toBuffer(clip);
    } else if (const QString file = clipboardImageFile(); !file.isEmpty()) {
        try {
            const std::filesystem::path fsPath = toFsPath(file);
            const io::Bytes bytes = io::readFile(fsPath);
            const io::FileType* type = m_fileTypes.detect(bytes, fsPath);
            if (!type) {
                throw io::FormatError("The file format is not supported.");
            }
            const auto loaded = type->load(bytes);
            image = core::ImageBuffer(loaded->size());
            image.pixels = core::flatten(*loaded);
        } catch (const std::exception& e) {
            showError(this, tx("Paste"), tx(e.what()));
            return;
        }
    } else {
        showError(this, tx("Paste"), tx("The clipboard does not contain an image."));
        return;
    }
    if (target == PasteTarget::NewImage || !m_document) {
        addDocument(core::documentFromImage(image), QString(), QString());
        return;
    }
    canvas()->commitTool();
    const core::Size canvasSize = m_document->size();
    if (image.width() > canvasSize.width || image.height() > canvasSize.height) {
        // DLG-PASTE-SIZE ⚠︎ wording not verified against the original
        const int choice = showMessage(this, tx("Paste"),
                                       tx("The image being pasted is larger than the canvas. What would you like to do?"),
                                       {tx("Expand canvas"),
                                        tx("Keep canvas size"), tx("Cancel")});
        if (choice < 0 || choice == 2) {
            return;
        }
        if (choice == 0) {
            const core::Size grown{std::max(canvasSize.width, image.width()),
                                   std::max(canvasSize.height, image.height())};
            core::resizeCanvas(*m_document, grown, core::Anchor::TopLeft, canvas()->secondaryColor());
            canvas()->fitIfLarger();
        }
    }
    if (target == PasteTarget::NewLayer) {
        core::addNewLayer(*m_document);
    }
    const core::Point origin = core::pastePosition(m_document->size(), image.size, canvas()->visibleTopLeft());
    setTool(QStringLiteral("move-pixels"));
    canvas()->pasteIntoTool(std::move(image), origin,
                            target == PasteTarget::NewLayer ? "Paste into New Layer" : "Paste");
}

bool MainWindow::maybeSaveImage(int index) {
    if (index < 0 || index >= int(m_images.size())) {
        return true;
    }
    if (!m_images[std::size_t(index)]->document->isModified()) {
        return true;
    }
    setCurrentImage(index);
    return maybeSave();
}

bool MainWindow::closeAll() {
    // SHELL-12: one combined prompt for several unsaved images, the usual one for a single image.
    std::vector<int> dirty;
    for (int i = 0; i < int(m_images.size()); ++i) {
        if (m_images[std::size_t(i)]->document->isModified()) {
            dirty.push_back(i);
        }
    }
    if (dirty.size() >= 2) {
        canvas()->commitTool();
        QList<UnsavedImage> list;
        int selected = 0;
        for (std::size_t k = 0; k < dirty.size(); ++k) {
            const OpenImage& image = *m_images[std::size_t(dirty[k])];
            list.push_back({imageName(image), documentThumbnail(*image.document, QSize(192, 128))});
            if (dirty[k] == currentImageIndex()) {
                selected = int(k);
            }
        }
        const int choice = askSaveImages(this, list, selected,
                                         [this, &dirty](int k) { setCurrentImage(dirty[std::size_t(k)]); });
        if (choice < 0) {
            return false;
        }
        if (choice == 0) {
            for (const int index : dirty) {
                setCurrentImage(index);
                if (!save()) { // canceled while saving: close nothing ⚠︎
                    return false;
                }
            }
        }
        while (!m_images.empty()) {
            closeImage(int(m_images.size()) - 1);
        }
        return true;
    }
    while (!m_images.empty()) {
        const int index = int(m_images.size()) - 1;
        if (!maybeSaveImage(index)) {
            return false;
        }
        closeImage(index);
    }
    return true;
}

void MainWindow::saveAll() {
    const int current = currentImageIndex();
    for (int i = 0; i < int(m_images.size()); ++i) {
        const OpenImage& image = *m_images[std::size_t(i)];
        if (image.document->isModified() || image.path.isEmpty()) {
            setCurrentImage(i);
            if (!save()) {
                break;
            }
        }
    }
    setCurrentImage(current);
}

QString MainWindow::imageName(const OpenImage& image) const {
    if (image.path.isEmpty()) {
        return image.untitledName.isEmpty() ? tx("Untitled") : image.untitledName;
    }
    return QFileInfo(image.path).fileName();
}

void MainWindow::updateTab(int index) {
    if (index < 0 || index >= int(m_images.size())) {
        return;
    }
    const OpenImage& image = *m_images[std::size_t(index)];
    // Shown in the tab without extension, as in the design ("landscape").
    m_tabs->updateTab(index, image.path.isEmpty() ? imageName(image) : QFileInfo(image.path).completeBaseName(),
                      image.document->isModified());
}

QStringList MainWindow::recentFiles() const {
    QStringList files = QSettings().value(QStringLiteral("recent/files")).toStringList();
    files.erase(std::remove_if(files.begin(), files.end(), [](const QString& f) { return !QFileInfo::exists(f); }),
                files.end());
    return files;
}

void MainWindow::addRecentFile(const QString& path) {
    // At most 8 entries ⚠︎ count not verified against the original
    QSettings settings;
    QStringList files = settings.value(QStringLiteral("recent/files")).toStringList();
    files.removeAll(path);
    files.prepend(path);
    while (files.size() > 8) {
        files.removeLast();
    }
    settings.setValue(QStringLiteral("recent/files"), files);
}

QString MainWindow::paletteFolder() {
    // Own folder under ~/.local/share/<name>/palettes ⚠︎ location in the original:
    // "Documents/paint.net User Files/Palettes"
    const QString dir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + QStringLiteral("/palettes");
    QDir().mkpath(dir);
    return dir;
}

void MainWindow::showPaletteMenu(const QPoint& globalPos) {
    // As in the original: saved palettes from the palette folder, then the three commands
    QMenu menu(this);
    const QFileInfoList files =
        QDir(paletteFolder()).entryInfoList({QStringLiteral("*.txt")}, QDir::Files, QDir::Name | QDir::IgnoreCase);
    for (const QFileInfo& file : files) {
        menu.addAction(file.completeBaseName(), this, [this, path = file.absoluteFilePath()] { loadPalette(path); });
    }
    if (!files.isEmpty()) {
        menu.addSeparator();
    }
    menu.addAction(m_actions->action(QStringLiteral("EDIT-17-SAVE")));
    menu.addAction(m_actions->action(QStringLiteral("EDIT-17-FOLDER")));
    menu.addSeparator();
    menu.addAction(m_actions->action(QStringLiteral("EDIT-17-RESET")));
    menu.exec(globalPos);
}

void MainWindow::loadPalette(const QString& path) {
    try {
        QVector<QColor> colors;
        for (const core::ColorBgra c : io::readPaletteFile(toFsPath(path))) {
            colors.push_back(toQColor(c));
        }
        m_colorsPanel->setPalette(colors);
    } catch (const std::exception& e) {
        showError(this, tx("The palette could not be opened"),
                  QStringLiteral("“%1”: %2").arg(QFileInfo(path).fileName(), tx(e.what())));
    }
}

void MainWindow::savePaletteAs() {
    QString path = QFileDialog::getSaveFileName(this, tx("Save Palette As"),
                                                paletteFolder() + QStringLiteral("/Palette.txt"),
                                                tx("Palettes (*.txt)"));
    if (path.isEmpty()) {
        return;
    }
    if (QFileInfo(path).suffix().isEmpty()) {
        path += QStringLiteral(".txt");
    }
    try {
        std::vector<core::ColorBgra> colors;
        for (const QColor& c : m_colorsPanel->palette()) {
            colors.push_back(toBgra(c));
        }
        io::writePaletteFile(toFsPath(path), colors);
    } catch (const std::exception& e) {
        showError(this, tx("The palette could not be saved"),
                  QStringLiteral("“%1”: %2").arg(QFileInfo(path).fileName(), tx(e.what())));
    }
}

void MainWindow::showColorProfileDialog() {
    if (!m_document) {
        return;
    }
    canvas()->commitTool();
    const auto& icc = m_document->metadata().iccProfile;
    const QByteArray current(reinterpret_cast<const char*>(icc.data()), qsizetype(icc.size()));
    ColorProfileDialog dialog(current, this);
    if (dialog.exec() != QDialog::Accepted || dialog.choice() == ColorProfileDialog::Choice::Cancel) {
        return;
    }
    const QByteArray chosen = dialog.chosenProfile();
    std::vector<std::uint8_t> bytes(chosen.cbegin(), chosen.cend());
    if (dialog.choice() == ColorProfileDialog::Choice::Assign) {
        core::assignColorProfile(*m_document, std::move(bytes));
        return;
    }
    // Convert: transform the pixels of all layers from the old to the new profile (tile by tile)
    const QColorSpace from = current.isEmpty() ? QColorSpace(QColorSpace::SRgb) : QColorSpace::fromIccProfile(current);
    const QColorSpace to = chosen.isEmpty() ? QColorSpace(QColorSpace::SRgb) : QColorSpace::fromIccProfile(chosen);
    if (!from.isValid() || !to.isValid()) {
        showError(this, tx("Color Profile"), tx("This color profile cannot be converted (RGB matrix profiles only)."));
        return;
    }
    const QColorTransform transform = from.transformationToColorSpace(to);
    QApplication::setOverrideCursor(Qt::WaitCursor);
    std::vector<core::Layer> layers = m_document->layers();
    for (core::Layer& layer : layers) {
        core::TiledSurface& surface = layer.surface;
        for (int ty = 0; ty < surface.tilesY(); ++ty) {
            for (int tx = 0; tx < surface.tilesX(); ++tx) {
                if (surface.isTileEmpty(tx, ty)) {
                    continue; // transparent stays transparent
                }
                core::TileData& tile = surface.mutableTile(tx, ty);
                QImage img(reinterpret_cast<uchar*>(tile.data()), core::kTileSize, core::kTileSize,
                           core::kTileSize * 4, QImage::Format_ARGB32);
                img.applyColorTransform(transform);
            }
        }
        surface.shareUniformTiles();
    }
    QApplication::restoreOverrideCursor();
    core::convertColorProfile(*m_document, std::move(bytes), std::move(layers));
}

void MainWindow::showResizeDialog() {
    if (!m_document) {
        return;
    }
    canvas()->commitTool();
    ResizeImageDialog dialog(m_document->size(), m_document->dpiX(), this);
    if (dialog.exec() == QDialog::Accepted &&
        core::resizeImage(*m_document, dialog.imageSize(), dialog.resamplingMode(), dialog.gammaCorrect(), dialog.dpi(),
                          dialog.dpi())) {
        canvas()->fitIfLarger();
    }
}

void MainWindow::showCanvasSizeDialog() {
    if (!m_document) {
        return;
    }
    canvas()->commitTool();
    CanvasSizeDialog dialog(m_document->size(), m_document->dpiX(), canvas()->primaryColor(), canvas()->secondaryColor(),
                            this);
    if (dialog.exec() == QDialog::Accepted &&
        core::resizeCanvas(*m_document, dialog.imageSize(), dialog.anchor(), dialog.fill())) {
        canvas()->fitIfLarger();
    }
}

void MainWindow::runEffect(const effects::Effect& effect, bool repeat) {
    if (!m_document) {
        return;
    }
    canvas()->commitTool();
    effects::EffectEnvironment env;
    env.primary = canvas()->primaryColor();
    env.secondary = canvas()->secondaryColor();
    runEffectInteractive(effect, *m_document, env, this, repeat);
    if (const effects::Effect* last = lastEffect()) {
        actions().action(QStringLiteral("FX-MISC-01"))
            ->setText(tx("Repeat %1").arg(tx(last->info().name)));
    }
    updateActionStates();
}

void MainWindow::showLayerProperties(int index) {
    if (!m_document || index < 0 || index >= m_document->layerCount()) {
        return;
    }
    LayerPropertiesDialog dialog(*m_document, index, this);
    if (dialog.exec() == QDialog::Accepted) {
        dialog.commit();
    }
}

void MainWindow::importLayerFromFile() {
    if (!m_document) {
        return;
    }
    const QString dir = currentPath().isEmpty() ? QString() : QFileInfo(currentPath()).absolutePath();
    const QStringList paths =
        QFileDialog::getOpenFileNames(this, tx("Import from File"), dir, openFilter());
    if (!paths.isEmpty()) {
        importLayers(paths);
    }
}

void MainWindow::importLayers(const QStringList& paths) {
    if (!m_document) {
        return;
    }
    canvas()->commitTool();
    std::optional<bool> grow; // ask once, applies to all files
    for (const QString& path : paths) {
        try {
            const std::filesystem::path fsPath = toFsPath(path);
            const io::Bytes bytes = io::readFile(fsPath);
            const io::FileType* type = m_fileTypes.detect(bytes, fsPath);
            if (!type) {
                throw io::FormatError("The file format is not supported.");
            }
            const auto loaded = type->load(bytes);
            core::ImageBuffer image(loaded->size());
            image.pixels = core::flatten(*loaded);
            if (!grow && (image.width() > m_document->size().width || image.height() > m_document->size().height)) {
                const int choice = showMessage(this, tx("Import from File"),
                                               tx("The image is larger than the canvas. What would you like to do?"),
                                               {tx("Expand canvas"),
                                                tx("Keep canvas")});
                if (choice < 0) {
                    return;
                }
                grow = choice == 0;
            }
            core::addImageAsLayer(*m_document, image, QFileInfo(path).completeBaseName().toStdString(), {0, 0},
                                  grow.value_or(false), "Import from File", "import");
            if (grow.value_or(false)) {
                canvas()->fitIfLarger();
            }
        } catch (const std::exception& e) {
            showError(this, tx("The file could not be imported"),
                      QStringLiteral("“%1”: %2").arg(QFileInfo(path).fileName(), tx(e.what())));
        }
    }
}

void MainWindow::openFiles(const QStringList& paths) {
    for (const QString& path : paths) {
        openFile(path);
    }
    // From the second program start: bring the window to the front.
    if (isMinimized()) {
        showNormal();
    }
    raise();
    activateWindow();
}

namespace {

QStringList localFiles(const QMimeData* mime) {
    QStringList files;
    if (!mime || !mime->hasUrls()) {
        return files;
    }
    for (const QUrl& url : mime->urls()) {
        if (url.isLocalFile() && QFileInfo(url.toLocalFile()).isFile()) {
            files << url.toLocalFile();
        }
    }
    return files;
}

} // namespace

void MainWindow::dragEnterEvent(QDragEnterEvent* event) {
    if (!localFiles(event->mimeData()).isEmpty()) {
        event->acceptProposedAction();
    }
}

void MainWindow::dropEvent(QDropEvent* event) {
    const QStringList files = localFiles(event->mimeData());
    if (files.isEmpty()) {
        return;
    }
    event->acceptProposedAction();
    // SHELL-11: dropping onto the image bar always opens; over the workspace with an open image
    // it asks ⚠︎ (wording not verified in the original: drag & drop crashes there under Wine).
    const bool overTabs = m_tabs->rect().contains(m_tabs->mapFrom(this, event->position().toPoint()));
    bool asLayers = false;
    if (m_document && !overTabs) {
        const int choice = showMessage(this, tx("Open or Import"),
                                       files.size() == 1
                                           ? tx("Do you want to open the image, or add it as a new layer to the current image?")
                                           : tx("Do you want to open the images, or add them as new layers to the current image?"),
                                       {tx("Open"), tx("Add as Layers")});
        if (choice < 0) {
            return;
        }
        asLayers = choice == 1;
    }
    // Only do the work after the drag operation has ended (dialogs, errors)
    QTimer::singleShot(0, this, [this, files, asLayers] {
        if (asLayers) {
            importLayers(files);
        } else {
            openFiles(files);
        }
    });
}

QString MainWindow::documentName() const {
    if (!m_document) {
        return {};
    }
    return imageName(*m_current);
}

void MainWindow::updateSelectionStatus() {
    if (!m_document || m_document->selection().isEmpty()) {
        m_statusBar->setSelectionSize(std::nullopt);
        m_workspace->topRuler()->setHighlight(std::nullopt);
        m_workspace->leftRuler()->setHighlight(std::nullopt);
        return;
    }
    const core::Rect b = m_document->selection().bounds();
    m_statusBar->setSelectionSize(QSize(b.width, b.height));
    m_workspace->topRuler()->setHighlight(std::pair{double(b.left()), double(b.right())});
    m_workspace->leftRuler()->setHighlight(std::pair{double(b.top()), double(b.bottom())});
}

void MainWindow::setUnit(int unit) {
    m_unit = unit;
    const char* ids[] = {"VIEW-08-PX", "VIEW-08-IN", "VIEW-08-CM"};
    m_actions->action(QString::fromLatin1(ids[unit]))->setChecked(true);
    QSettings().setValue(QStringLiteral("view/unit"), unit);
    updateUnits();
}

void MainWindow::updateUnits() {
    const double dpi = m_document ? m_document->dpiX() : 96.0;
    const auto unit = MeasurementUnit(m_unit);
    m_statusBar->setUnit(unit, dpi);
    m_workspace->topRuler()->setUnit(unit, dpi);
    m_workspace->leftRuler()->setUnit(unit, dpi);
}

void MainWindow::onDocumentChanged(const core::DocumentChange& change) {
    using Kind = core::DocumentChange::Kind;
    if (change.kind == Kind::Selection) {
        updateSelectionStatus();
        updateActionStates();
        pluginEvent(ZEN_EVENT_SELECTION_CHANGED, m_document);
        return;
    }
    if (change.kind == Kind::Metadata) {
        updateUnits();
    }
    if (change.kind == Kind::Layers || change.kind == Kind::LayerProperties || change.kind == Kind::Size) {
        m_layersPanel->refresh();
        updateSelectionStatus();
    } else {
        m_layersPanel->scheduleThumbnailUpdate();
    }
    if (ImageTab* tab = m_tabs->tab(currentImageIndex())) {
        tab->scheduleThumbnailUpdate();
    }
    updateActionStates();
    pluginEvent(ZEN_EVENT_DOCUMENT_CHANGED, m_document);
}

void MainWindow::pluginEvent(int type, core::Document* document, const QString& text) {
    // Changes in the middle of an edit of a plugin are reported once, after it.
    if (m_plugins && !(document && plugins::host::editing(document))) {
        m_plugins->contributions().dispatch(static_cast<zen_event_type>(type), document, text);
    }
}

void MainWindow::connectPlugins() {
    if (!m_plugins) {
        return;
    }
    for (const auto& item : m_plugins->contributions().statusItems) {
        QLabel* label = m_statusBar->addExtraLabel(item->id);
        zen_status_item* raw = item.get();
        item->changed = [label, raw] {
            label->setText(raw->text);
            label->setToolTip(raw->tooltip);
            label->setVisible(!raw->text.isEmpty());
        };
        item->changed();
    }
    auto colors = [this] { pluginEvent(ZEN_EVENT_COLORS_CHANGED, nullptr); };
    connect(m_colorsPanel, &ColorsPanel::primaryColorChanged, this, colors);
    connect(m_colorsPanel, &ColorsPanel::secondaryColorChanged, this, colors);
    updateActionStates(); // commands that need a document or ask the plugin
}

void MainWindow::onHistoryChanged() {
    m_historyPanel->refresh();
    updateTitle();
    updateActionStates();
}

void MainWindow::updateTitle() {
    const QString name = documentName();
    const bool modified = m_document && m_document->isModified();
    const QString app = QString::fromUtf8(build::kProjectName);
    setWindowTitle(name.isEmpty() ? app : QStringLiteral("%1%2 — %3").arg(name, modified ? QStringLiteral(" •") : QString(), app));
    m_titleBar->setDocumentTitle(name, modified);
    // Shown in the tab without extension, as in the design ("landscape").
    updateTab(currentImageIndex());
}

void MainWindow::updateActionStates() {
    const bool hasDoc = m_document != nullptr;
    ActionCatalog& a = *m_actions;
    a.setAvailable(QStringLiteral("FILE-05"), hasDoc);
    a.setAvailable(QStringLiteral("FILE-06"), hasDoc);
    a.setAvailable(QStringLiteral("FILE-09"), hasDoc);
    a.setAvailable(QStringLiteral("FILE-07"), hasDoc);
    a.setAvailable(QStringLiteral("FILE-08"), hasDoc);
    a.setAvailable(QStringLiteral("FILE-10"), hasDoc);
    a.setAvailable(QStringLiteral("EDIT-01"), hasDoc && m_document->history().canUndo());
    a.setAvailable(QStringLiteral("EDIT-02"), hasDoc && m_document->history().canRedo());
    a.setAvailable(QStringLiteral("VIEW-01"), hasDoc && canvas()->scale() < tools::kMaxZoom - 1e-9);
    a.setAvailable(QStringLiteral("VIEW-02"), hasDoc && canvas()->scale() > tools::kMinZoom + 1e-9);
    a.setAvailable(QStringLiteral("VIEW-03"), hasDoc);
    a.setAvailable(QStringLiteral("VIEW-05"), hasDoc);
    a.setAvailable(QStringLiteral("VIEW-06"), hasDoc);
    for (const auto& fx : effects::EffectRegistry::builtin().all()) {
        a.setAvailable(QString::fromStdString(fx->info().inventoryId), hasDoc);
    }
    if (m_plugins) {
        for (const auto& fx : m_plugins->contributions().effects) {
            a.setAvailable(QString::fromStdString(fx->info().inventoryId), hasDoc);
        }
        for (const plugins::Command& c : m_plugins->contributions().commands) {
            a.setAvailable(c.id, (hasDoc || !c.needsDocument) && c.isEnabled());
        }
    }
    a.setAvailable(QStringLiteral("FX-MISC-01"), hasDoc && lastEffect());
    const bool hasSelection = hasDoc && !m_document->selection().isEmpty();
    a.setAvailable(QStringLiteral("EDIT-11"), hasDoc);
    for (const char* id : {"EDIT-03", "EDIT-04", "EDIT-05"}) {
        a.setAvailable(QString::fromLatin1(id), hasDoc);
    }
    const QMimeData* clip = QApplication::clipboard()->mimeData();
    const bool hasImage = clipboardHasImage();
    const bool hasOutline = clip && clip->hasFormat(QString::fromLatin1(kSelectionMime));
    a.setAvailable(QStringLiteral("EDIT-06"), hasSelection);
    a.setAvailable(QStringLiteral("EDIT-07"), hasDoc && hasImage);
    a.setAvailable(QStringLiteral("EDIT-08"), hasDoc && hasImage);
    a.setAvailable(QStringLiteral("EDIT-09"), hasImage);
    for (const char* id : {"EDIT-10-REPLACE", "EDIT-10-UNION", "EDIT-10-EXCLUDE", "EDIT-10-INTERSECT", "EDIT-10-XOR"}) {
        a.setAvailable(QString::fromLatin1(id), hasDoc && hasOutline);
    }
    for (const char* id : {"EDIT-12", "EDIT-13", "EDIT-14", "EDIT-15", "IMG-01", "VIEW-04"}) {
        a.setAvailable(QString::fromLatin1(id), hasSelection);
    }
    a.setAvailable(QStringLiteral("IMG-10"), hasDoc && m_document->layerCount() > 1);
    for (const char* id : {"IMG-03", "IMG-11", "IMG-04", "IMG-05", "IMG-06", "IMG-07", "IMG-08", "IMG-09", "LAY-01",
                           "LAY-03", "LAY-05", "LAY-06", "LAY-07", "LAY-08", "LAY-09"}) {
        a.setAvailable(QString::fromLatin1(id), hasDoc);
    }
    const int active = hasDoc ? m_document->activeLayerIndex() : 0;
    const int layers = hasDoc ? m_document->layerCount() : 0;
    a.setAvailable(QStringLiteral("LAY-02"), hasDoc && layers > 1);
    a.setAvailable(QStringLiteral("LAY-04"), hasDoc && active > 0);
    a.setAvailable(QStringLiteral("LAY-10"), hasDoc && active < layers - 1);
    a.setAvailable(QStringLiteral("LAY-11"), hasDoc && active > 0);
    for (const char* id : {"LAY-14", "LAY-15", "LAY-18"}) {
        a.setAvailable(QString::fromLatin1(id), hasDoc && active < layers - 1);
    }
    for (const char* id : {"LAY-16", "LAY-17", "LAY-19"}) {
        a.setAvailable(QString::fromLatin1(id), hasDoc && active > 0);
    }
    a.setAvailable(QStringLiteral("LAY-12"), hasDoc);
    a.setAvailable(QStringLiteral("LAY-13"), hasDoc);
}

// --- Files ------------------------------------------------------------------------------------

QString MainWindow::openFilter() const {
    QStringList all;
    QStringList filters;
    for (const auto& type : m_fileTypes.all()) {
        all << extensionPatterns(type->info());
        filters << filterFor(type->info());
    }
    filters.prepend(tx("All Images (%1)").arg(all.join(u' ')));
    filters << tx("All Files (*)");
    return filters.join(QStringLiteral(";;"));
}

void MainWindow::showOpenDialog() {
    const QString dir = currentPath().isEmpty() ? QString() : QFileInfo(currentPath()).absolutePath();
    const QStringList paths = QFileDialog::getOpenFileNames(this, tx("Open"), dir, openFilter());
    for (const QString& path : paths) {
        openFile(path);
    }
}

bool MainWindow::openFile(const QString& path) {
    // Already open: just switch to it.
    const QString absolute = QFileInfo(path).absoluteFilePath();
    for (int i = 0; i < int(m_images.size()); ++i) {
        if (m_images[std::size_t(i)]->path == absolute) {
            setCurrentImage(i);
            return true;
        }
    }
    try {
        const std::filesystem::path fsPath = toFsPath(path);
        const io::Bytes bytes = io::readFile(fsPath);
        const io::FileType* type = m_fileTypes.detect(bytes, fsPath);
        if (!type) {
            throw io::FormatError("The file format is not supported.");
        }
        auto document = type->load(bytes);
        // An untouched empty start image is replaced ⚠︎ behavior of the original observed, not confirmed.
        const bool replacePristine = m_images.size() == 1 && m_images.front()->path.isEmpty() &&
                                     !m_images.front()->document->isModified() &&
                                     m_images.front()->document->history().count() == 0;
        addDocument(std::move(document), absolute, QString::fromStdString(type->info().id));
        if (replacePristine) {
            closeImage(0);
        }
        addRecentFile(absolute);
        return true;
    } catch (const std::exception& e) {
        showError(this, tx("The file could not be opened"),
                  QStringLiteral("“%1”: %2").arg(QFileInfo(path).fileName(), tx(e.what())));
        return false;
    }
}

void MainWindow::showNewImageDialog() {
    core::Size initial = m_lastNewSize;
    // Prefilled with the size of the image on the clipboard (as in the original).
    const QImage clip = QApplication::clipboard()->image();
    if (!clip.isNull()) {
        initial = {clip.width(), clip.height()};
    }
    NewImageDialog dialog(initial, m_document ? m_document->dpiX() : 96.0, this);
    if (dialog.exec() != QDialog::Accepted) {
        return;
    }
    m_lastNewSize = dialog.imageSize();
    newDocument(dialog.imageSize(), dialog.dpi());
}

bool MainWindow::maybeSave() {
    if (!m_document || !m_document->isModified()) {
        return true;
    }
    switch (askSaveChanges(this, documentName())) {
    case 0:
        return save();
    case 1:
        return true;
    default:
        return false;
    }
}

bool MainWindow::save() {
    if (!m_document) {
        return false;
    }
    const io::FileType* type = m_current->typeId.isEmpty() ? nullptr : m_fileTypes.byId(m_current->typeId.toStdString());
    if (m_current->path.isEmpty() || !type || !type->info().canSave) {
        return saveAs();
    }
    // Options dialog on the first save of each document, afterwards with the same values ⚠︎.
    return saveTo(m_current->path, *type, !m_current->optionsChosen);
}

QString MainWindow::saveFilter(const io::FileType& type) const { return filterFor(type.info()); }

bool MainWindow::saveAs() {
    if (!m_document) {
        return false;
    }
    const io::FileType* current =
        m_current->typeId.isEmpty() ? nullptr : m_fileTypes.byId(m_current->typeId.toStdString());
    if (!current || !current->info().canSave) {
        current = m_fileTypes.byId("pdn");
    }
    QStringList filters;
    QList<SaveFileFilter> portalFilters;
    std::vector<const io::FileType*> types;
    int initial = 0;
    for (const auto& type : m_fileTypes.all()) {
        if (type->info().canSave) {
            if (type.get() == current) {
                initial = int(types.size());
            }
            types.push_back(type.get());
            filters << saveFilter(*type);
            SaveFileFilter f{saveFilter(*type), {}};
            for (const auto& e : type->info().extensions) {
                f.extensions << QString::fromStdString(e);
            }
            portalFilters << f;
        }
    }
    QString selected = filters[initial];
    QString suggestion = m_current->path;
    if (suggestion.isEmpty()) {
        suggestion = tx("Untitled.") + QString::fromStdString(current->info().extensions.front());
    }
    // System dialog via the desktop portal: pinned places, network drives and desktop search
    // stay usable, the format names appear in full. Without a portal: Qt's dialog.
    QString path;
    int chosen = initial;
    const QFileInfo suggestionInfo(suggestion);
    // Suggest the name without extension: the portal dialog does not swap it when the format changes, so
    // ".pdn" would remain at the top although DDS is selected. The selected format's extension is added afterwards.
    if (const auto choice = portalSaveFile(this, tx("Save As"),
                                           suggestionInfo.isAbsolute() ? suggestionInfo.absolutePath() : QString(),
                                           suggestionInfo.completeBaseName(), portalFilters, initial)) {
        path = choice->path;
        chosen = choice->filterIndex;
    } else {
        path = QFileDialog::getSaveFileName(this, tx("Save As"), suggestion,
                                            filters.join(QStringLiteral(";;")), &selected);
        chosen = std::max(0, int(filters.indexOf(selected)));
    }
    if (path.isEmpty()) {
        return false;
    }
    // Format changed in the dialog but the name still has the old extension: match it to the selected format
    const QString adjusted = adjustSaveExtension(path, portalFilters, chosen, initial);
    // The dialog only checked the name without extension: confirm overwriting the real file ourselves
    if (adjusted != path) {
        path = adjusted;
        if (QFileInfo::exists(path) &&
            showMessage(this, tx("Confirm Save As"),
                        tx("\"%1\" already exists. Do you want to replace it?").arg(QFileInfo(path).fileName()),
                        {tx("Replace"), tx("Cancel")}) != 0) {
            return false;
        }
    }
    const io::FileType* type = m_fileTypes.byPath(toFsPath(path));
    if (!type || !type->info().canSave) {
        type = types[std::size_t(chosen)];
    }
    return saveTo(path, *type, true);
}

bool MainWindow::saveTo(const QString& path, const io::FileType& type, bool askOptions) {
    const QString typeId = QString::fromStdString(type.info().id);
    if (!type.info().supportsLayers && m_document->layerCount() > 1) {
        if (!askFlatten(this)) {
            return false;
        }
        core::flattenDocument(*m_document);
    }
    io::PropertyValues options = m_saveOptions[typeId];
    if (askOptions && !type.saveOptions().empty()) {
        SaveOptionsDialog dialog(type, *m_document, options, this);
        if (dialog.exec() != QDialog::Accepted) {
            return false;
        }
        options = dialog.values();
        m_saveOptions[typeId] = options;
    }
    try {
        const io::Bytes bytes = type.save(*m_document, options);
        io::writeFileAtomic(toFsPath(path), bytes);
    } catch (const std::exception& e) {
        showError(this, tx("The file could not be saved"),
                  QStringLiteral("“%1”: %2").arg(QFileInfo(path).fileName(), tx(e.what())));
        return false;
    }
    m_document->history().setClean();
    if (m_recovery) {
        m_recovery->remove(m_current->recoveryKey);
    }
    m_current->recoveryPending = false;
    m_current->path = QFileInfo(path).absoluteFilePath();
    m_current->typeId = typeId;
    m_current->optionsChosen = true;
    addRecentFile(m_current->path);
    updateTitle();
    pluginEvent(ZEN_EVENT_DOCUMENT_SAVED, m_document, m_current->path);
    return true;
}

// --- Window -----------------------------------------------------------------------------------

void MainWindow::closeEvent(QCloseEvent* event) {
    if (closeAll()) {
        savePanelOffsets();
        if (m_recovery) {
            m_recovery->finish(); // normal exit: do not offer recovery
        }
        event->accept();
    } else {
        event->ignore();
    }
}

void MainWindow::showEvent(QShowEvent* event) {
    QWidget::showEvent(event);
    if (!m_shown) {
        m_shown = true;
        // Only now does the canvas know its real size.
        QTimer::singleShot(0, this, [this] {
            loadPanelOffsets();
            QSettings settings;
            settings.remove(QStringLiteral("panels/detached")); // old, global setting
            for (const auto& [key, panel] : panels()) {
                if (panel->isVisible() && settings.value(QStringLiteral("panels/%1/detached").arg(key)).toBool()) {
                    setPanelDetached(key, true);
                }
            }
            canvas()->setFocus(Qt::OtherFocusReason);
            canvas()->fitIfLarger();
            m_workspace->updatePanelShadows();
        });
        // Display profile (colord): at startup, when moving to another screen and
        // when a different profile is assigned in the system.
        updateDisplayProfile();
        if (QWindow* handle = windowHandle()) {
            connect(handle, &QWindow::screenChanged, this, [this] { updateDisplayProfile(); });
        }
        auto* watcher = new DisplayProfileWatcher(this);
        connect(watcher, &DisplayProfileWatcher::changed, this, [this] { updateDisplayProfile(); });
    }
}

void MainWindow::updateDisplayProfile() {
    m_displayProfile = displayProfileFor(windowHandle() ? windowHandle()->screen() : screen());
    canvas()->setDisplayColorSpace(m_displayProfile.space);
}

void MainWindow::changeEvent(QEvent* event) {
    if (event->type() == QEvent::WindowStateChange) {
        m_titleBar->updateWindowState();
        updateFrameMargins();
    }
    QWidget::changeEvent(event);
}

void MainWindow::updateFrameMargins() {
    // Frameless window: 1 px border as outline, none when maximized.
    const int margin = (m_options.clientSideDecorations && !isMaximized() && !isFullScreen()) ? 1 : 0;
    layout()->setContentsMargins(margin, margin, margin, margin);
}

void MainWindow::paintEvent(QPaintEvent* /*event*/) {
    QPainter p(this);
    p.fillRect(rect(), Theme::color(&ThemeColors::bgWindow));
    if (m_options.clientSideDecorations && !isMaximized() && !isFullScreen()) {
        p.setPen(Theme::color(&ThemeColors::borderControl));
        p.drawRect(rect().adjusted(0, 0, -1, -1));
    }
}

Qt::Edges MainWindow::edgesAt(QPoint pos) const {
    Qt::Edges edges;
    if (isMaximized() || isFullScreen()) {
        return edges;
    }
    if (pos.x() < kResizeBorder) {
        edges |= Qt::LeftEdge;
    }
    if (pos.x() >= width() - kResizeBorder) {
        edges |= Qt::RightEdge;
    }
    if (pos.y() < kResizeBorder) {
        edges |= Qt::TopEdge;
    }
    if (pos.y() >= height() - kResizeBorder) {
        edges |= Qt::BottomEdge;
    }
    return edges;
}

bool MainWindow::eventFilter(QObject* watched, QEvent* event) {
    // Resize at the window edge (frameless window).

    const auto type = event->type();
    if (type != QEvent::MouseMove && type != QEvent::MouseButtonPress && type != QEvent::HoverMove) {
        return QWidget::eventFilter(watched, event);
    }
    auto* widget = qobject_cast<QWidget*>(watched);
    if (!widget || widget->window() != this) {
        return QWidget::eventFilter(watched, event);
    }
    const QPoint pos = mapFromGlobal(QCursor::pos());
    const Qt::Edges edges = edgesAt(pos);
    if (type == QEvent::MouseButtonPress && edges && static_cast<QMouseEvent*>(event)->button() == Qt::LeftButton) {
        if (QWindow* handle = windowHandle()) {
            handle->startSystemResize(edges);
            return true;
        }
    }
    if (type == QEvent::MouseMove && static_cast<QMouseEvent*>(event)->buttons() != Qt::NoButton) {
        return QWidget::eventFilter(watched, event);
    }
    Qt::CursorShape shape = Qt::ArrowCursor;
    if (edges == (Qt::LeftEdge | Qt::TopEdge) || edges == (Qt::RightEdge | Qt::BottomEdge)) {
        shape = Qt::SizeFDiagCursor;
    } else if (edges == (Qt::RightEdge | Qt::TopEdge) || edges == (Qt::LeftEdge | Qt::BottomEdge)) {
        shape = Qt::SizeBDiagCursor;
    } else if (edges & (Qt::LeftEdge | Qt::RightEdge)) {
        shape = Qt::SizeHorCursor;
    } else if (edges & (Qt::TopEdge | Qt::BottomEdge)) {
        shape = Qt::SizeVerCursor;
    }
    if (edges && !m_resizeCursor) {
        QGuiApplication::setOverrideCursor(shape);
        m_resizeCursor = true;
    } else if (edges && m_resizeCursor) {
        QGuiApplication::changeOverrideCursor(shape);
    } else if (!edges && m_resizeCursor) {
        QGuiApplication::restoreOverrideCursor();
        m_resizeCursor = false;
    }
    return QWidget::eventFilter(watched, event);
}

} // namespace zen::ui
