// SPDX-License-Identifier: GPL-3.0-or-later
#include <zen/ui/MainWindow.h>

#include <zen/core/LayerOperations.h>
#include <zen/io/FileAccess.h>
#include <zen/render/CanvasView.h>
#include <zen/tools/ZoomLevels.h>
#include <zen/ui/ActionCatalog.h>
#include <zen/ui/BuildInfo.h>
#include <zen/ui/Dialogs.h>
#include <zen/ui/Panels.h>
#include <zen/ui/Shell.h>
#include <zen/ui/Theme.h>

#include <QAction>
#include <QApplication>
#include <QClipboard>
#include <QCloseEvent>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QMouseEvent>
#include <QPainter>
#include <QShortcut>
#include <QTimer>
#include <QVBoxLayout>
#include <QWindow>

#include <filesystem>
#include <set>

namespace zen::ui {

using tokens::ThemeColors;
namespace m = tokens::metrics;

namespace {

constexpr int kResizeBorder = 6;

std::filesystem::path toFsPath(const QString& path) { return {QFile::encodeName(path).toStdString()}; }

QString extensionPatterns(const io::FileTypeInfo& info) {
    QStringList patterns;
    for (const std::string& ext : info.extensions) {
        patterns << QStringLiteral("*.") + QString::fromStdString(ext);
    }
    return patterns.join(u' ');
}

QString filterFor(const io::FileTypeInfo& info) {
    return QStringLiteral("%1 (%2)").arg(QString::fromStdString(info.name), extensionPatterns(info));
}

} // namespace

// --- Workspace --------------------------------------------------------------------------------

Workspace::Workspace(QWidget* parent) : QWidget(parent), m_canvas(new render::CanvasView(this)) {
    m_canvas->setColors(Theme::canvasColors());
    m_canvas->setFrameShape(QFrame::NoFrame);
}

void Workspace::addPanel(FloatingPanel* panel) {
    m_panels.append(panel);
    panel->installEventFilter(this);
    connect(panel, &FloatingPanel::geometryChangedByUser, this, &Workspace::updatePanelShadows);
    panel->raise();
}

void Workspace::resizeEvent(QResizeEvent* event) {
    QWidget::resizeEvent(event);
    m_canvas->setGeometry(0, 1, width(), height() - 1);
    for (FloatingPanel* panel : m_panels) {
        panel->placeInParent();
    }
    updatePanelShadows();
}

void Workspace::paintEvent(QPaintEvent* /*event*/) {
    QPainter p(this);
    p.fillRect(QRect(0, 0, width(), 1), Theme::color(&ThemeColors::borderSubtle));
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
        if (panel->isVisible()) {
            const QPoint topLeft = m_canvas->viewport()->mapFrom(this, panel->geometry().topLeft());
            rects.append(QRect(topLeft, panel->size()));
        }
    }
    m_canvas->setPanelShadows(rects, m::floatRadius);
}

// --- MainWindow -------------------------------------------------------------------------------

MainWindow::MainWindow(const Options& options, QWidget* parent)
    : QWidget(parent), m_options(options), m_fileTypes(io::FileTypeRegistry::createDefault()),
      m_tools(tools::ToolRegistry::createDefault()), m_actions(new ActionCatalog(this)),
      m_titleBar(new TitleBar(*m_actions, options.clientSideDecorations, this)),
      m_commandBar(new CommandBar(*m_actions, this)), m_optionsBar(new OptionsBar(this)), m_imageTab(new ImageTab(this)),
      m_workspace(new Workspace(this)), m_statusBar(new StatusBar(*m_actions, this)),
      m_toolsPanel(new ToolsPanel(m_tools, m_workspace)), m_historyPanel(new HistoryPanel(*m_actions, m_workspace)),
      m_layersPanel(new LayersPanel(*m_actions, m_workspace)), m_colorsPanel(new ColorsPanel(m_workspace)) {
    setObjectName(QStringLiteral("mainWindow"));
    setWindowTitle(QString::fromUtf8(build::kProjectName));
    setMinimumSize(720, 480);
    if (m_options.clientSideDecorations) {
        setWindowFlag(Qt::FramelessWindowHint);
        setAttribute(Qt::WA_Hover);
        qApp->installEventFilter(this);
    }

    auto* root = new QVBoxLayout(this);
    root->setSpacing(0);
    root->addWidget(m_titleBar);

    auto* header = new QHBoxLayout;
    header->setContentsMargins(0, 0, 10, 0);
    header->setSpacing(10);
    auto* bars = new QVBoxLayout;
    bars->setSpacing(1);
    bars->setContentsMargins(0, 0, 0, 3);
    bars->addWidget(m_commandBar);
    auto* optionsRow = new QHBoxLayout;
    optionsRow->setContentsMargins(8, 0, 0, 0);
    optionsRow->addWidget(m_optionsBar);
    bars->addLayout(optionsRow);
    header->addLayout(bars, 1);
    header->addWidget(m_imageTab, 0, Qt::AlignTop);
    root->addLayout(header);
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

    std::vector<tools::ToolInfo> available;
    for (const auto& tool : m_tools.all()) {
        available.push_back(tool->info());
    }
    m_optionsBar->setAvailableTools(available);

    bindActions();

    auto* canvas = m_workspace->canvas();
    connect(canvas, &render::CanvasView::scaleChanged, this, [this](double scale) {
        m_statusBar->setScale(scale);
        updateActionStates();
    });
    connect(canvas, &render::CanvasView::cursorMoved, this,
            [this](QPoint pos, bool /*inside*/) { m_statusBar->setCursorPosition(pos); });
    connect(canvas, &render::CanvasView::cursorLeft, this, [this] { m_statusBar->setCursorPosition(std::nullopt); });
    connect(m_statusBar, &StatusBar::scaleRequested, canvas, &render::CanvasView::setScaleCentered);
    connect(m_toolsPanel, &ToolsPanel::toolRequested, this, &MainWindow::setTool);
    connect(m_optionsBar, &OptionsBar::toolRequested, this, &MainWindow::setTool);
    connect(m_historyPanel, &HistoryPanel::positionRequested, this, [this](int position) {
        if (m_document) {
            m_document->history().goTo(*m_document, position);
        }
    });
    connect(m_imageTab, &ImageTab::closeRequested, this, [this] {
        if (maybeSave()) {
            closeDocument();
        }
    });

    // Tool keys without modifiers; pressing repeatedly cycles through the group.
    std::set<char> keys;
    for (const tools::ToolInfo& info : tools::toolCatalog()) {
        keys.insert(info.shortcutKey);
    }
    for (char key : keys) {
        auto* shortcut = new QShortcut(QKeySequence(QString(QChar::fromLatin1(key))), this);
        shortcut->setContext(Qt::WindowShortcut);
        connect(shortcut, &QShortcut::activated, this, [this, key] {
            const tools::Tool* current = m_tools.byId(m_toolId.toStdString());
            if (tools::Tool* next = m_tools.nextForKey(key, current)) {
                setTool(QString::fromStdString(next->info().id));
            }
        });
    }

    setTool(QStringLiteral("pan"));
    newDocument({800, 600});
    resize(1440, 900);
}

MainWindow::~MainWindow() {
    if (m_options.clientSideDecorations) {
        qApp->removeEventFilter(this);
        if (m_resizeCursor) {
            QGuiApplication::restoreOverrideCursor();
        }
    }
    m_workspace->canvas()->setDocument(nullptr);
    if (m_document) {
        m_document->removeListener(m_listenerId);
        m_document->history().setListener({});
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
    a.bind(QStringLiteral("VIEW-01"), [this] { canvas()->zoomIn(); });
    a.bind(QStringLiteral("VIEW-02"), [this] { canvas()->zoomOut(); });
    a.bind(QStringLiteral("VIEW-03"), [this] { canvas()->fitToWindow(); });
    a.bind(QStringLiteral("VIEW-05"), [this] { canvas()->actualSize(); });
    a.bind(QStringLiteral("VIEW-06"),
           [this] { canvas()->setPixelGridVisible(m_actions->action(QStringLiteral("VIEW-06"))->isChecked()); });
    a.bind(QStringLiteral("IMG-10"), [this] {
        if (m_document) {
            core::flattenDocument(*m_document);
        }
    });
    const std::pair<const char*, FloatingPanel*> panels[] = {
        {"WIN-TOOLS", m_toolsPanel}, {"WIN-HIST", m_historyPanel}, {"WIN-LAYERS", m_layersPanel}, {"WIN-COLORS", m_colorsPanel}};
    for (const auto& [id, panel] : panels) {
        const QString sid = QString::fromLatin1(id);
        FloatingPanel* p = panel;
        a.action(sid)->setChecked(true);
        a.bind(sid, [this, sid, p] { togglePanel(sid, p, m_actions->action(sid)->isChecked()); });
        connect(p, &FloatingPanel::closeRequested, this, [this, sid, p] { togglePanel(sid, p, false); });
    }
    a.bind(QStringLiteral("DLG-ABOUT"), [this] {
        AboutDialog dialog(this);
        dialog.exec();
    });
}

void MainWindow::togglePanel(const QString& actionId, FloatingPanel* panel, bool visible) {
    m_actions->action(actionId)->setChecked(visible);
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
    m_toolId = id;
    canvas()->setTool(tool);
    const tools::ToolInfo info = tool->info();
    m_toolsPanel->setCurrentTool(id);
    m_optionsBar->setTool(info);
    m_statusBar->setToolHint(QString::fromStdString(info.iconName), QString::fromStdString(info.statusHint));
}

// --- Document ---------------------------------------------------------------------------------

void MainWindow::newDocument(core::Size size, double dpi) {
    auto document = core::Document::createBlank(size);
    document->setDpi(dpi, dpi);
    setDocument(std::move(document), QString(), QString());
}

void MainWindow::setDocument(std::unique_ptr<core::Document> document, const QString& path, const QString& typeId) {
    canvas()->setDocument(nullptr);
    m_historyPanel->setDocument(nullptr);
    m_layersPanel->setDocument(nullptr);
    if (m_document) {
        m_document->removeListener(m_listenerId);
        m_document->history().setListener({});
    }
    m_document = std::move(document);
    m_path = path;
    m_typeId = typeId;
    m_optionsChosen = false;
    if (m_document) {
        m_listenerId = m_document->addListener([this](const core::DocumentChange& c) { onDocumentChanged(c); });
        m_document->history().setListener([this] { onHistoryChanged(); });
    }
    canvas()->setDocument(m_document.get());
    m_historyPanel->setDocument(m_document.get());
    m_layersPanel->setDocument(m_document.get());
    m_imageTab->setVisible(m_document != nullptr);
    m_imageTab->setDocument(m_document.get(), documentName(), m_document && m_document->isModified());
    m_statusBar->setZoomEnabled(m_document != nullptr);
    m_statusBar->setScale(canvas()->scale());
    updateTitle();
    updateActionStates();
}

void MainWindow::closeDocument() { setDocument(nullptr, QString(), QString()); }

QString MainWindow::documentName() const {
    if (!m_document) {
        return {};
    }
    return m_path.isEmpty() ? QStringLiteral("Untitled") : QFileInfo(m_path).fileName();
}

void MainWindow::onDocumentChanged(const core::DocumentChange& change) {
    using Kind = core::DocumentChange::Kind;
    if (change.kind == Kind::Layers || change.kind == Kind::LayerProperties) {
        m_layersPanel->refresh();
    } else {
        m_layersPanel->scheduleThumbnailUpdate();
    }
    m_imageTab->scheduleThumbnailUpdate();
    updateActionStates();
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
    m_imageTab->setDocument(m_document.get(), m_path.isEmpty() ? name : QFileInfo(m_path).completeBaseName(),
                            modified);
}

void MainWindow::updateActionStates() {
    const bool hasDoc = m_document != nullptr;
    ActionCatalog& a = *m_actions;
    a.setAvailable(QStringLiteral("FILE-05"), hasDoc);
    a.setAvailable(QStringLiteral("FILE-06"), hasDoc);
    a.setAvailable(QStringLiteral("FILE-09"), hasDoc);
    a.setAvailable(QStringLiteral("EDIT-01"), hasDoc && m_document->history().canUndo());
    a.setAvailable(QStringLiteral("EDIT-02"), hasDoc && m_document->history().canRedo());
    a.setAvailable(QStringLiteral("VIEW-01"), hasDoc && canvas()->scale() < tools::kMaxZoom - 1e-9);
    a.setAvailable(QStringLiteral("VIEW-02"), hasDoc && canvas()->scale() > tools::kMinZoom + 1e-9);
    a.setAvailable(QStringLiteral("VIEW-03"), hasDoc);
    a.setAvailable(QStringLiteral("VIEW-05"), hasDoc);
    a.setAvailable(QStringLiteral("VIEW-06"), hasDoc);
    a.setAvailable(QStringLiteral("IMG-10"), hasDoc && m_document->layerCount() > 1);
}

// --- Files ------------------------------------------------------------------------------------

QString MainWindow::openFilter() const {
    QStringList all;
    QStringList filters;
    for (const auto& type : m_fileTypes.all()) {
        all << extensionPatterns(type->info());
        filters << filterFor(type->info());
    }
    filters.prepend(QStringLiteral("All Images (%1)").arg(all.join(u' ')));
    filters << QStringLiteral("All Files (*)");
    return filters.join(QStringLiteral(";;"));
}

void MainWindow::showOpenDialog() {
    if (!maybeSave()) {
        return;
    }
    const QString dir = m_path.isEmpty() ? QString() : QFileInfo(m_path).absolutePath();
    const QString path = QFileDialog::getOpenFileName(this, QStringLiteral("Open"), dir, openFilter());
    if (!path.isEmpty()) {
        openFile(path);
    }
}

bool MainWindow::openFile(const QString& path) {
    try {
        const std::filesystem::path fsPath = toFsPath(path);
        const io::Bytes bytes = io::readFile(fsPath);
        const io::FileType* type = m_fileTypes.detect(bytes, fsPath);
        if (!type) {
            throw io::FormatError("The file format is not supported.");
        }
        auto document = type->load(bytes);
        setDocument(std::move(document), QFileInfo(path).absoluteFilePath(), QString::fromStdString(type->info().id));
        return true;
    } catch (const std::exception& e) {
        showError(this, QStringLiteral("The file could not be opened"),
                  QStringLiteral("“%1”: %2").arg(QFileInfo(path).fileName(), QString::fromUtf8(e.what())));
        return false;
    }
}

void MainWindow::showNewImageDialog() {
    if (!maybeSave()) {
        return;
    }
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
    const io::FileType* type = m_typeId.isEmpty() ? nullptr : m_fileTypes.byId(m_typeId.toStdString());
    if (m_path.isEmpty() || !type || !type->info().canSave) {
        return saveAs();
    }
    // Options dialog on the first save of each document, afterwards with the same values ⚠︎.
    return saveTo(m_path, *type, !m_optionsChosen);
}

QString MainWindow::saveFilter(const io::FileType& type) const { return filterFor(type.info()); }

bool MainWindow::saveAs() {
    if (!m_document) {
        return false;
    }
    QStringList filters;
    const io::FileType* current = m_typeId.isEmpty() ? nullptr : m_fileTypes.byId(m_typeId.toStdString());
    if (!current || !current->info().canSave) {
        current = m_fileTypes.byId("png");
    }
    for (const auto& type : m_fileTypes.all()) {
        if (type->info().canSave) {
            filters << saveFilter(*type);
        }
    }
    QString selected = saveFilter(*current);
    QString suggestion = m_path;
    if (suggestion.isEmpty()) {
        suggestion = QStringLiteral("Untitled.") + QString::fromStdString(current->info().extensions.front());
    }
    QString path = QFileDialog::getSaveFileName(this, QStringLiteral("Save As"), suggestion,
                                                filters.join(QStringLiteral(";;")), &selected);
    if (path.isEmpty()) {
        return false;
    }
    const io::FileType* type = m_fileTypes.byPath(toFsPath(path));
    if (!type || !type->info().canSave) {
        // No known extension: use the format of the selected filter and append its default extension.
        for (const auto& candidate : m_fileTypes.all()) {
            if (saveFilter(*candidate) == selected) {
                type = candidate.get();
            }
        }
        if (!type) {
            type = current;
        }
        path += QStringLiteral(".") + QString::fromStdString(type->info().extensions.front());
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
        showError(this, QStringLiteral("The file could not be saved"),
                  QStringLiteral("“%1”: %2").arg(QFileInfo(path).fileName(), QString::fromUtf8(e.what())));
        return false;
    }
    m_document->history().setClean();
    m_path = QFileInfo(path).absoluteFilePath();
    m_typeId = typeId;
    m_optionsChosen = true;
    updateTitle();
    return true;
}

// --- Window -----------------------------------------------------------------------------------

void MainWindow::closeEvent(QCloseEvent* event) {
    if (maybeSave()) {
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
            canvas()->setFocus(Qt::OtherFocusReason);
            canvas()->fitIfLarger();
            m_workspace->updatePanelShadows();
        });
    }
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
