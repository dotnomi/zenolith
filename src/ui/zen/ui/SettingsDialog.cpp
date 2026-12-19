// SPDX-License-Identifier: GPL-3.0-or-later
#include <zen/tools/ToolRegistry.h>
#include <zen/ui/BuildInfo.h>
#include <zen/ui/DesktopIntegration.h>
#include <zen/ui/Dialogs.h>
#include <zen/ui/FieldWidgets.h>
#include <zen/ui/LineIcon.h>
#include <zen/ui/SettingsDialog.h>
#include <zen/ui/Shell.h>
#include <zen/ui/Theme.h>
#include <zen/ui/Widgets.h>
#include <zen/ui/Translate.h>

#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QComboBox>
#include <QDateTime>
#include <QDesktopServices>
#include <QDir>
#include <QFontDatabase>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QInputDevice>
#include <QLabel>
#include <QListWidget>
#include <QPainter>
#include <QPushButton>
#include <QScreen>
#include <QScrollArea>
#include <QStackedWidget>
#include <QStandardPaths>
#include <QSysInfo>
#include <QTreeWidget>
#include <QUrl>
#include <QVBoxLayout>

#include <thread>

namespace zen::ui {

namespace {

QLabel* note(const QString& text, QWidget* parent) {
    auto* l = new QLabel(text, parent);
    l->setWordWrap(true);
    l->setProperty("role", "secondary");
    return l;
}

QLabel* sectionTitle(const QString& text, QWidget* parent) {
    auto* l = new QLabel(text, parent);
    QFont f = Theme::font(tokens::font::sizeBody, tokens::font::weightSemibold);
    l->setFont(f);
    return l;
}

QVBoxLayout* pageLayout(QWidget* page) {
    auto* v = new QVBoxLayout(page);
    v->setContentsMargins(4, 0, 4, 0);
    v->setSpacing(10);
    return v;
}

/// Color swatch as a button (canvas border).
class ColorButton : public QAbstractButton {
public:
    explicit ColorButton(QWidget* parent) : QAbstractButton(parent) {
        setFixedSize(44, 28);
        setCursor(Qt::PointingHandCursor);
    }
    void setColor(const QColor& c) {
        m_color = c;
        update();
    }
    [[nodiscard]] QColor color() const { return m_color; }

protected:
    void paintEvent(QPaintEvent* /*event*/) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        QColor border = Theme::color(&tokens::ThemeColors::borderControl);
        p.setPen(QPen(border, 1));
        QColor fill = m_color;
        if (!isEnabled()) {
            fill.setAlphaF(0.35);
        }
        p.setBrush(fill);
        p.drawRoundedRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5), 6, 6);
    }

private:
    QColor m_color;
};

QString yesNo(bool v) { return v ? tx("Yes") : tx("No"); }

} // namespace

SettingsDialog::SettingsDialog(const AppSettings& settings, Hooks hooks, QWidget* parent)
    : ModernDialog(tx("Settings"), parent), m_settings(settings), m_hooks(std::move(hooks)),
      m_nav(new QListWidget(this)), m_pages(new QStackedWidget(this)) {
    setObjectName(QStringLiteral("settingsDialog"));
    auto* row = new QHBoxLayout;
    row->setSpacing(16);
    m_nav->setObjectName(QStringLiteral("settingsNav"));
    m_nav->setFixedWidth(200);
    m_nav->setIconSize(QSize(18, 18));
    m_nav->setFrameShape(QFrame::NoFrame);
    m_nav->setSpacing(1);
    row->addWidget(m_nav);
    row->addWidget(m_pages, 1);
    contentLayout()->addLayout(row, 1);

    const std::pair<const char*, const char*> pages[] = {
        {"User Interface", "monitor"}, {"Canvas", "image"},   {"Tools", "paintbrush"},
        {"Pen & Tablet", "pencil"},     {"Graphics", "activity"},  {"Color Management", "winColors"},
        {"Diagnostics", "properties"},
    };
    for (const auto& [name, icon] : pages) {
        m_nav->addItem(new QListWidgetItem(lineIcon(QString::fromUtf8(icon)), tx(name)));
    }
    m_pages->addWidget(buildInterfacePage());
    m_pages->addWidget(buildCanvasPage());
    m_toolsPage = new QWidget;
    m_pages->addWidget(m_toolsPage);
    rebuildToolsPage();
    m_pages->addWidget(buildPenPage());
    m_pages->addWidget(buildGraphicsPage());
    m_pages->addWidget(buildColorPage());
    m_pages->addWidget(buildDiagnosticsPage());
    connect(m_nav, &QListWidget::currentRowChanged, m_pages, &QStackedWidget::setCurrentIndex);
    m_nav->setCurrentRow(0);

    addButton(tx("Close"), true, QDialog::Accepted);
    resize(860, 600);
}

void SettingsDialog::setPage(int index) { m_nav->setCurrentRow(index); }
int SettingsDialog::pageCount() const { return m_pages->count(); }

void SettingsDialog::changed() {
    m_settings.save();
    if (m_hooks.apply) {
        m_hooks.apply(m_settings);
    }
}

// --- User interface ----------------------------------------------------------------------------

QWidget* SettingsDialog::buildInterfacePage() {
    auto* page = new QWidget;
    auto* v = pageLayout(page);
    auto flag = [&](const QString& text, const QString& id, bool AppSettings::*member) {
        auto* box = new QCheckBox(text, page);
        box->setObjectName(id);
        box->setChecked(m_settings.*member);
        connect(box, &QCheckBox::toggled, this, [this, member](bool on) {
            m_settings.*member = on;
            changed();
        });
        v->addWidget(box);
    };
    flag(tx("Animations"), QStringLiteral("animations"), &AppSettings::animations);
    flag(tx("Translucent windows"), QStringLiteral("translucentWindows"), &AppSettings::translucentWindows);
    flag(tx("Scroll beyond the edge of the image (overscroll)"), QStringLiteral("overscroll"),
         &AppSettings::overscroll);
    flag(tx("Automatically scroll when drawing at the edge of the window"), QStringLiteral("autoScroll"),
         &AppSettings::autoScroll);
    flag(tx("Automatically select the next visible layer after hiding a layer"),
         QStringLiteral("autoSelectNextLayer"), &AppSettings::autoSelectNextLayer);

    auto* schemeRow = new QHBoxLayout;
    schemeRow->addWidget(new QLabel(tx("Color scheme:"), page));
    auto* scheme = new QComboBox(page);
    scheme->setObjectName(QStringLiteral("colorScheme"));
    scheme->addItems({tx("Default"), tx("Blue"), tx("Light"),
                      tx("Dark")});
    scheme->setCurrentIndex(int(m_settings.colorScheme));
    scheme->setToolTip(tx("“Default” follows the system appearance and accent color."));
    connect(scheme, &QComboBox::currentIndexChanged, this, [this](int i) {
        m_settings.colorScheme = ColorScheme(i);
        changed();
    });
    schemeRow->addWidget(scheme);
    schemeRow->addStretch(1);
    v->addSpacing(6);
    v->addLayout(schemeRow);

    auto* langRow = new QHBoxLayout;
    langRow->addWidget(new QLabel(tx("Language:"), page));
    auto* language = new QComboBox(page);
    language->setObjectName(QStringLiteral("language"));
    language->addItem(QStringLiteral("Deutsch"), QStringLiteral("de"));
    language->addItem(QStringLiteral("English"), QStringLiteral("en"));
    language->setCurrentIndex(std::max(0, language->findData(m_settings.language)));
    connect(language, &QComboBox::currentIndexChanged, this, [this, language](int i) {
        m_settings.language = language->itemData(i).toString();
        changed();
    });
    langRow->addWidget(language);
    langRow->addStretch(1);
    v->addLayout(langRow);
    v->addWidget(note(tx("Changing the user interface language requires restarting %1.")
                          .arg(QString::fromUtf8(build::kProjectName)),
                      page));
    addPortableSection(v, page);
    v->addStretch(1);
    return page;
}

void SettingsDialog::addPortableSection(QVBoxLayout* v, QWidget* page) {
    // Only the portable builds: packages register themselves during installation.
    const QString executable = portableExecutable();
    if (executable.isEmpty()) {
        return;
    }
    v->addSpacing(12);
    v->addWidget(sectionTitle(tx("System Integration"), page));
    v->addWidget(note(tx("This portable edition can register itself with the system: an entry in the applications menu, “Open With” for image files, opening .pdn files with %1 by default, and thumbnails in the file manager. Only your user profile is changed.")
                          .arg(QString::fromUtf8(build::kProjectName)),
                      page));
    auto* row = new QHBoxLayout;
    auto* button = new QPushButton(page);
    button->setObjectName(QStringLiteral("desktopIntegration"));
    auto* status = new QLabel(page);
    status->setObjectName(QStringLiteral("desktopIntegrationStatus"));
    auto update = [button, status] {
        const bool on = desktopIntegrated();
        button->setText(on ? tx("Unregister") : tx("Register with System"));
        status->setText(on ? tx("✔ Registered") : QString());
    };
    update();
    connect(button, &QPushButton::clicked, this, [this, executable, update] {
        const QString error =
            desktopIntegrated() ? removeDesktopIntegration() : integrateDesktop(executable);
        if (!error.isEmpty()) {
            showMessage(this, tx("System Integration"), tx("The file could not be written: ") + error,
                        {tx("OK")}, 0);
        }
        update();
    });
    row->addWidget(button);
    row->addWidget(status);
    row->addStretch(1);
    v->addLayout(row);
    v->addWidget(note(tx("ℹ If the file is moved or replaced by a new version, the registration follows it to the new location after the next start."),
                      page));
}

// --- Canvas ------------------------------------------------------------------------------------

QWidget* SettingsDialog::buildCanvasPage() {
    auto* page = new QWidget;
    auto* v = pageLayout(page);
    auto* shadow = new QCheckBox(tx("Draw a shadow around the canvas"), page);
    shadow->setObjectName(QStringLiteral("canvasShadow"));
    shadow->setChecked(m_settings.canvasShadow);
    connect(shadow, &QCheckBox::toggled, this, [this](bool on) {
        m_settings.canvasShadow = on;
        changed();
    });
    v->addWidget(shadow);

    auto* colorRow = new QHBoxLayout;
    auto* custom = new QCheckBox(tx("Use a custom color for the canvas border"), page);
    custom->setObjectName(QStringLiteral("customCanvasColor"));
    custom->setChecked(m_settings.customCanvasColor);
    auto* swatch = new ColorButton(page);
    swatch->setObjectName(QStringLiteral("canvasColor"));
    swatch->setColor(m_settings.canvasColor);
    swatch->setEnabled(m_settings.customCanvasColor);
    swatch->setToolTip(tx("Choose the canvas border color"));
    connect(custom, &QCheckBox::toggled, this, [this, swatch](bool on) {
        m_settings.customCanvasColor = on;
        swatch->setEnabled(on);
        changed();
    });
    connect(swatch, &QAbstractButton::clicked, this, [this, swatch] {
        ColorDialog dialog(tx("Canvas border color"), m_settings.canvasColor, {}, this);
        if (dialog.exec() == QDialog::Accepted) {
            QColor c = dialog.color();
            c.setAlpha(255);
            m_settings.canvasColor = c;
            swatch->setColor(c);
            changed();
        }
    });
    colorRow->addWidget(custom);
    colorRow->addWidget(swatch);
    colorRow->addStretch(1);
    v->addLayout(colorRow);

    v->addSpacing(8);
    v->addWidget(new QLabel(tx("Transparency checkerboard brightness"), page));
    auto* brightness = new SliderField(tx("Transparency checkerboard brightness"), 0.0, 1.0, 0.75, 2,
                                       false, page);
    brightness->setObjectName(QStringLiteral("checkerBrightness"));
    brightness->setValue(m_settings.checkerBrightness);
    brightness->onChanged = [this](double value) {
        m_settings.checkerBrightness = value;
        changed();
    };
    v->addWidget(brightness);
    v->addStretch(1);
    return page;
}

// --- Tools -------------------------------------------------------------------------------------

void SettingsDialog::rebuildToolsPage() {
    // Rebuild the content (after "Reset" / "Load from Toolbar")
    if (QLayout* old = m_toolsPage->layout()) {
        QWidget().setLayout(old); // dispose of the old layout including its children
    }
    for (QWidget* child : m_toolsPage->findChildren<QWidget*>(QString(), Qt::FindDirectChildrenOnly)) {
        child->deleteLater();
    }
    auto* outer = new QVBoxLayout(m_toolsPage);
    outer->setContentsMargins(0, 0, 0, 0);
    auto* scroll = new QScrollArea(m_toolsPage);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    outer->addWidget(scroll);
    auto* page = new QWidget;
    scroll->setWidget(page);
    auto* v = pageLayout(page);
    v->addWidget(note(tx("You can choose which tool is active when %1 starts, and which default settings the toolbar items should have.")
                          .arg(QString::fromUtf8(build::kProjectName)),
                      page));
    auto* buttons = new QHBoxLayout;
    auto* take = new QPushButton(tx("Load from Toolbar"), page);
    take->setObjectName(QStringLiteral("takeFromToolbar"));
    auto* reset = new QPushButton(tx("Reset"), page);
    reset->setObjectName(QStringLiteral("resetTools"));
    buttons->addWidget(take);
    buttons->addWidget(reset);
    buttons->addStretch(1);
    v->addLayout(buttons);
    connect(take, &QPushButton::clicked, this, [this] {
        if (m_hooks.currentToolSettings) {
            m_settings.toolDefaults = m_hooks.currentToolSettings();
        }
        if (m_hooks.currentTool) {
            m_settings.defaultTool = m_hooks.currentTool();
        }
        changed();
        QMetaObject::invokeMethod(this, [this] { rebuildToolsPage(); }, Qt::QueuedConnection);
    });
    connect(reset, &QPushButton::clicked, this, [this] {
        const AppSettings defaults;
        m_settings.toolDefaults = defaults.toolDefaults;
        m_settings.defaultTool = defaults.defaultTool;
        changed();
        QMetaObject::invokeMethod(this, [this] { rebuildToolsPage(); }, Qt::QueuedConnection);
    });

    auto* toolRow = new QHBoxLayout;
    toolRow->addWidget(new QLabel(tx("Default tool:"), page));
    auto* tool = new QComboBox(page);
    tool->setObjectName(QStringLiteral("defaultTool"));
    for (const tools::ToolInfo& info : tools::toolCatalog()) {
        tool->addItem(lineIcon(QString::fromStdString(info.iconName)), tx(info.name, "tool"),
                      QString::fromStdString(info.id));
    }
    tool->setCurrentIndex(std::max(0, tool->findData(m_settings.defaultTool)));
    connect(tool, &QComboBox::currentIndexChanged, this, [this, tool](int i) {
        m_settings.defaultTool = tool->itemData(i).toString();
        changed();
    });
    toolRow->addWidget(tool);
    toolRow->addStretch(1);
    v->addLayout(toolRow);

    using O = tools::ToolOption;
    using Row = std::vector<O>;
    // Groups as in the original; wide groups split across several rows
    const std::pair<const char*, std::vector<Row>> groups[] = {
        {"Brushes and fills", {{O::BrushWidth, O::Hardness}}},
        {"Shape and style", {{O::ShapeKind, O::ShapeDrawType}, {O::CurveType}, {O::LineStyle}}},
        {"Selection", {{O::SelectionMode}}},
        {"Move pixels", {{O::Interpolation}}},
        {"Text", {{O::Font, O::FontSize}, {O::FontStyle, O::TextRenderMode, O::TextAlign}}},
        {"Gradient", {{O::GradientType}, {O::GradientMode, O::GradientRepeat}}},
        {"Magic wand, paint bucket, and recolor", {{O::FloodMode, O::Tolerance}, {O::ToleranceAlphaMode, O::RecolorSampling}}},
        {"Color picker", {{O::PickerSize}}},
        {"Sampling", {{O::Sampling}}},
        {"Options", {{O::Antialias, O::Blend}}},
    };
    for (const auto& [title, rows] : groups) {
        v->addSpacing(4);
        v->addWidget(sectionTitle(tx(title), page));
        for (const Row& options : rows) {
            auto* bar = new OptionsBar(page);
            bar->setSettings(&m_settings.toolDefaults);
            bar->showOptionsOnly(options);
            connect(bar, &OptionsBar::settingsChanged, this, &SettingsDialog::changed);
            v->addWidget(bar);
        }
    }
    v->addStretch(1);
}

// --- Pen & tablet ------------------------------------------------------------------------------

QWidget* SettingsDialog::buildPenPage() {
    auto* page = new QWidget;
    auto* v = pageLayout(page);
    auto* pressure = new QCheckBox(tx("Use pen pressure"), page);
    pressure->setObjectName(QStringLiteral("tabletPressure"));
    pressure->setChecked(m_settings.tabletPressure);
    connect(pressure, &QCheckBox::toggled, this, [this](bool on) {
        m_settings.tabletPressure = on;
        changed();
    });
    v->addWidget(pressure);
    v->addWidget(note(tx("This enables pressure sensitivity for pens and drawing tablets (Paintbrush, Eraser, Clone Stamp and Recolor: brush width follows pressure). Disabling it may fix compatibility problems."),
                      page));
    int pens = 0;
    for (const QInputDevice* device : QInputDevice::devices()) {
        if (device->type() == QInputDevice::DeviceType::Stylus || device->type() == QInputDevice::DeviceType::Airbrush ||
            device->type() == QInputDevice::DeviceType::Puck) {
            ++pens;
        }
    }
    v->addWidget(note(pens > 0 ? tx("✔ Detected pens or drawing tablets: %1").arg(pens)
                               : tx("⚠ No pens or drawing tablets were detected. (A pen is often only reported on first contact.)"),
                      page));
    v->addStretch(1);
    return page;
}

// --- Graphics ----------------------------------------------------------------------------------

QWidget* SettingsDialog::buildGraphicsPage() {
    auto* page = new QWidget;
    auto* v = pageLayout(page);
    // DEVIATION: The original renders via Direct2D/GPU; Zenolith computes on the CPU.
    auto* hw = new QCheckBox(tx("Use hardware acceleration for the user interface and canvas"),
                             page);
    hw->setChecked(false);
    hw->setEnabled(false);
    v->addWidget(hw);
    v->addWidget(note(tx("Not available yet: %1 currently renders the canvas, tools, adjustments and effects on the CPU.")
                          .arg(QString::fromUtf8(build::kProjectName)),
                      page));
    v->addSpacing(6);
    v->addWidget(sectionTitle(tx("Rendering device"), page));
    v->addWidget(note(tx("CPU with %1 threads (graphics system: %2)")
                          .arg(std::max(1u, std::thread::hardware_concurrency()))
                          .arg(QGuiApplication::platformName()),
                      page));
    v->addStretch(1);
    return page;
}

// --- Color management --------------------------------------------------------------------------

QWidget* SettingsDialog::buildColorPage() {
    auto* page = new QWidget;
    auto* v = pageLayout(page);
    // DEVIATION: The original controls "Windows Advanced Color" here (HDR/WCG of the display).
    auto* manage = new QCheckBox(tx("Use image color profiles for display"), page);
    manage->setObjectName(QStringLiteral("colorManagement"));
    manage->setChecked(m_settings.colorManagement);
    connect(manage, &QCheckBox::toggled, this, [this](bool on) {
        m_settings.colorManagement = on;
        changed();
    });
    v->addWidget(manage);
    v->addWidget(note(tx("For display, images are converted from their color profile (embedded, otherwise sRGB) to the screen profile assigned in the system (colord). The image data stays unchanged, and the profile is embedded again when saving."),
                      page));
    v->addSpacing(6);
    v->addWidget(sectionTitle(tx("Status"), page));
    const QString profile = m_hooks.imageProfile ? m_hooks.imageProfile() : QString();
    v->addWidget(note(profile.isEmpty() ? tx("ℹ The active image has no embedded color profile (sRGB).")
                                        : tx("ℹ Color profile of the active image: %1").arg(profile),
                      page));
    const DisplayProfile display = m_hooks.displayProfile ? m_hooks.displayProfile() : DisplayProfile{};
    QString displayText;
    if (display.fromSystem()) {
        displayText = tx("ℹ Screen color profile: %1").arg(display.description);
    } else if (!display.problem.isEmpty()) {
        displayText = tx("ℹ Screen color profile: %1 – %2").arg(display.description, display.problem);
    } else {
        displayText = tx("ℹ No color profile is assigned to the screen; %1 assumes sRGB. A profile can be assigned in the system settings under “Color”.")
                          .arg(QString::fromUtf8(build::kProjectName));
    }
    auto* displayNote = note(displayText, page);
    displayNote->setObjectName(QStringLiteral("displayProfileNote"));
    v->addWidget(displayNote);
    v->addWidget(note(tx("ℹ HDR and wide color gamut displays are not supported."), page));
    v->addStretch(1);
    return page;
}

// --- Diagnostics -------------------------------------------------------------------------------


QWidget* SettingsDialog::buildDiagnosticsPage() {
    auto* page = new QWidget;
    auto* v = pageLayout(page);
    const QString appDir = QCoreApplication::applicationDirPath();
    const bool portable = !portableExecutable().isEmpty();
    const double dpr = qApp->primaryScreen() ? qApp->primaryScreen()->devicePixelRatio() : 1.0;
    const double dpi = qApp->primaryScreen() ? qApp->primaryScreen()->logicalDotsPerInch() : 96.0;
    m_diagnostics = {
        {tx("Application"),
         QStringLiteral("%1 %2").arg(QString::fromUtf8(build::kProjectName), QString::fromUtf8(build::kVersion))},
        {tx("Qt version"), QString::fromLatin1(qVersion())},
        {tx("Install type"), portable ? tx("Portable") : tx("Installed")},
        {tx("Application directory"), appDir},
        {tx("Current directory"), QDir::currentPath()},
        {QString(), QString()},
        {tx("Current date and time"), QDateTime::currentDateTime().toString(Qt::ISODate)},
        {tx("Operating system"), QSysInfo::prettyProductName()},
        {tx("Kernel"), QSysInfo::kernelType() + u' ' + QSysInfo::kernelVersion()},
        {tx("CPU architecture"), QSysInfo::currentCpuArchitecture()},
        {tx("CPU threads"), QString::number(std::max(1u, std::thread::hardware_concurrency()))},
        {QString(), QString()},
        {tx("Language"), m_settings.language},
        {tx("Platform"), QGuiApplication::platformName()},
        {tx("UI Scaling"), tx("%1x (%2 DPI)").arg(dpr, 0, 'f', 2).arg(dpi, 0, 'f', 0)},
        {tx("Color scheme"), QStringLiteral("%1 (%2)")
                                              .arg(int(m_settings.colorScheme))
                                              .arg(Theme::kind() == ThemeKind::Dark ? QStringLiteral("dark")
                                                                                    : QStringLiteral("light"))},
        {tx("Animations"), yesNo(m_settings.animations)},
        {tx("Translucent Windows"), yesNo(m_settings.translucentWindows)},
        {tx("Pen pressure"), yesNo(m_settings.tabletPressure)},
        {tx("Color management"), yesNo(m_settings.colorManagement)},
        {tx("Display profile"), [this] {
             const DisplayProfile d = m_hooks.displayProfile ? m_hooks.displayProfile() : DisplayProfile{};
             return d.description.isEmpty() ? QStringLiteral("sRGB (assumed)")
                                            : d.description + (d.problem.isEmpty() ? QString() : QStringLiteral(" (unsupported)"));
         }()},
    };
    auto* tree = new QTreeWidget(page);
    tree->setObjectName(QStringLiteral("diagnostics"));
    tree->setHeaderLabels({tx("Item"), tx("Value")});
    tree->setRootIsDecorated(false);
    tree->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    for (const auto& [item, value] : m_diagnostics) {
        tree->addTopLevelItem(new QTreeWidgetItem({item, value}));
    }
    tree->header()->resizeSection(0, 200);
    v->addWidget(tree, 1);
    auto* buttons = new QHBoxLayout;
    auto* copy = new QPushButton(lineIcon(QStringLiteral("copy")), tx("Copy to Clipboard"), page);
    copy->setObjectName(QStringLiteral("copyDiagnostics"));
    connect(copy, &QPushButton::clicked, this, [this] { QApplication::clipboard()->setText(diagnosticsText()); });
    auto* folder = new QPushButton(lineIcon(QStringLiteral("open")), tx("Open Log Folder"), page);
    connect(folder, &QPushButton::clicked, this, [] {
        const QString dir = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
        QDir().mkpath(dir);
        QDesktopServices::openUrl(QUrl::fromLocalFile(dir));
    });
    buttons->addWidget(copy);
    buttons->addWidget(folder);
    buttons->addStretch(1);
    v->addLayout(buttons);
    return page;
}

QString SettingsDialog::diagnosticsText() const {
    QString text;
    for (const auto& [item, value] : m_diagnostics) {
        text += item.isEmpty() ? tx("\n") : tx("%1\t%2\n").arg(item, value);
    }
    return text;
}

} // namespace zen::ui
