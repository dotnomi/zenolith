// SPDX-License-Identifier: GPL-3.0-or-later
#include <zen/tools/ToolRegistry.h>
#include <zen/ui/BuildInfo.h>
#include <zen/ui/DesktopIntegration.h>
#include <zen/ui/Dialogs.h>
#include <zen/ui/FieldWidgets.h>
#include <zen/ui/LineIcon.h>
#include <zen/ui/PluginRepositoryDialog.h>
#include <zen/ui/SettingsDialog.h>
#include <zen/ui/Shell.h>
#include <zen/ui/Theme.h>
#include <zen/ui/Widgets.h>
#include <zen/ui/Translate.h>
#include <zen/plugins/PluginManager.h>
#include <zen/plugins/PluginPackage.h>
#include <zen/ui/UpdateDialog.h>

#include <QAbstractButton>
#include <QApplication>
#include <QButtonGroup>
#include <QConicalGradient>
#include <QCheckBox>
#include <QCryptographicHash>
#include <QClipboard>
#include <QComboBox>
#include <QDateTime>
#include <QDesktopServices>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QFrame>
#include <QGridLayout>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QInputDevice>
#include <QLabel>
#include <QRadioButton>
#include <QListWidget>
#include <QLocale>
#include <QPainter>
#include <QPushButton>
#include <QTemporaryDir>
#include <QPointer>
#include <QScreen>
#include <QScrollArea>
#include <QStackedWidget>
#include <QStandardPaths>
#include <QSysInfo>
#include <QUrl>
#include <QVBoxLayout>

#include <thread>

namespace zen::ui {

namespace {

/// Translated name of an accent preset.
QString accentName(const QString& id) {
    if (id == QLatin1String("violet")) return tx("Violet");
    if (id == QLatin1String("blue")) return tx("Blue");
    if (id == QLatin1String("teal")) return tx("Teal");
    if (id == QLatin1String("green")) return tx("Green");
    if (id == QLatin1String("yellow")) return tx("Yellow");
    if (id == QLatin1String("orange")) return tx("Orange");
    if (id == QLatin1String("red")) return tx("Red");
    if (id == QLatin1String("pink")) return tx("Pink");
    if (id == QLatin1String("slate")) return tx("Slate");
    return tx("System");
}

/// Round color swatch of the accent color row. Without a color: "System" (color wheel).
class AccentSwatch : public QAbstractButton {
public:
    AccentSwatch(const QString& id, std::optional<QColor> color, QWidget* parent)
        : QAbstractButton(parent), m_color(color) {
        setObjectName(QStringLiteral("accent-") + (id.isEmpty() ? QStringLiteral("system") : id));
        setCheckable(true);
        setAttribute(Qt::WA_Hover);
        setCursor(Qt::PointingHandCursor);
        setFixedSize(28, 28);
        const QString name = accentName(id);
        setToolTip(name);
        setAccessibleName(name);
    }

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        const QRectF outer = QRectF(rect()).adjusted(1, 1, -1, -1);
        const QRectF dot = outer.adjusted(4, 4, -4, -4);
        if (isChecked() || underMouse() || hasFocus()) {
            QColor ring = Theme::color(&tokens::ThemeColors::textPrimary);
            if (!isChecked()) {
                ring.setAlphaF(0.35f);
            }
            p.setPen(QPen(ring, 2));
            p.setBrush(Qt::NoBrush);
            p.drawEllipse(outer);
        }
        p.setPen(Qt::NoPen);
        if (m_color) {
            p.setBrush(*m_color);
        } else {
            QConicalGradient wheel(dot.center(), 90);
            const QColor stops[] = {QColor(0xD9, 0x34, 0x45), QColor(0xE0, 0x6A, 0x12), QColor(0xC2, 0x8A, 0x00),
                                    QColor(0x2E, 0x8B, 0x4A), QColor(0x0E, 0x86, 0x8C), QColor(0x1F, 0x6F, 0xD6),
                                    QColor(0x5B, 0x57, 0xE0), QColor(0xD1, 0x4A, 0x8E)};
            const int n = int(std::size(stops));
            for (int i = 0; i < n; ++i) {
                wheel.setColorAt(double(i) / n, stops[i]);
            }
            wheel.setColorAt(1.0, stops[0]);
            p.setBrush(wheel);
        }
        p.drawEllipse(dot);
    }

private:
    std::optional<QColor> m_color;
};

QLabel* note(const QString& text, QWidget* parent) {
    auto* l = new QLabel(text, parent);
    l->setWordWrap(true);
    l->setProperty("role", "secondary");
    return l;
}

/// Round "i" badge in front of information notes.
class InfoBadge : public QWidget {
public:
    explicit InfoBadge(QWidget* parent) : QWidget(parent) { setFixedSize(18, 18); }

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        p.setPen(Qt::NoPen);
        p.setBrush(Theme::color(&tokens::ThemeColors::bgSelected));
        p.drawEllipse(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5));
        p.setPen(Theme::color(&tokens::ThemeColors::accentFg));
        p.setFont(Theme::font(11, tokens::font::weightSemibold));
        p.drawText(rect(), Qt::AlignCenter, QStringLiteral("i"));
    }
};

/// Information note: badge and text. The label carries `objectName` (for tests).
QWidget* infoNote(const QString& text, QWidget* parent, const QString& objectName = {}) {
    auto* row = new QWidget(parent);
    auto* h = new QHBoxLayout(row);
    h->setContentsMargins(0, 0, 0, 0);
    h->setSpacing(8);
    h->addWidget(new InfoBadge(row), 0, Qt::AlignTop);
    auto* label = note(text, row);
    label->setObjectName(objectName);
    h->addWidget(label, 1);
    return row;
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
        {"Updates", "update"},          {"Plugins", "plugin"},     {"Diagnostics", "properties"},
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
    m_pages->addWidget(buildUpdatesPage());
    m_pages->addWidget(buildPluginsPage());
    m_pages->addWidget(buildDiagnosticsPage());
    for (const Hooks::Page& page : m_hooks.pluginPages) {
        m_nav->addItem(new QListWidgetItem(lineIcon(page.icon.isEmpty() ? QStringLiteral("plugin") : page.icon), page.title));
        auto* widget = new QWidget;
        widget->setObjectName(page.id);
        auto* v = pageLayout(widget);
        auto* scroll = new QScrollArea(widget);
        scroll->setProperty("flat", true);
        scroll->setWidgetResizable(true);
        scroll->setFrameShape(QFrame::NoFrame);
        scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        scroll->setWidget(page.build(scroll));
        v->addWidget(scroll, 1);
        m_pages->addWidget(widget);
    }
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
    scheme->addItems({tx("System"), tx("Light"), tx("Dark")});
    scheme->setCurrentIndex(int(m_settings.colorScheme));
    scheme->setToolTip(tx("“System” follows the light or dark appearance of the desktop."));
    connect(scheme, &QComboBox::currentIndexChanged, this, [this](int i) {
        m_settings.colorScheme = ColorScheme(i);
        changed();
    });
    schemeRow->addWidget(scheme);
    schemeRow->addStretch(1);
    v->addSpacing(6);
    v->addLayout(schemeRow);

    auto* accentRow = new QHBoxLayout;
    accentRow->setSpacing(2);
    accentRow->addWidget(new QLabel(tx("Accent color:"), page));
    accentRow->addSpacing(6);
    auto* accents = new QButtonGroup(page);
    accents->setExclusive(true);
    auto addSwatch = [&](const QString& id, std::optional<QColor> color) {
        auto* swatch = new AccentSwatch(id, color, page);
        swatch->setChecked(m_settings.accent == id);
        accents->addButton(swatch);
        connect(swatch, &QAbstractButton::toggled, this, [this, id](bool on) {
            if (on && m_settings.accent != id) {
                m_settings.accent = id;
                changed();
            }
        });
        accentRow->addWidget(swatch);
    };
    addSwatch(QString(), std::nullopt);
    for (const AccentPreset& preset : accentPresets()) {
        addSwatch(preset.id, preset.color);
    }
    accentRow->addStretch(1);
    v->addLayout(accentRow);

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
    v->addWidget(infoNote(tx("If the file is moved or replaced by a new version, the registration follows it to the new location after the next start."),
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

    // Transparent areas: checkerboard (with brightness) or one color of choice ("green screen")
    v->addSpacing(8);
    v->addWidget(new QLabel(tx("Show transparent areas as"), page));
    auto* checkerboard = new QRadioButton(tx("Checkerboard"), page);
    checkerboard->setObjectName(QStringLiteral("transparencyCheckerboard"));
    auto* brightnessLabel = new QLabel(tx("Checkerboard brightness"), page);
    brightnessLabel->setContentsMargins(26, 0, 0, 0);
    auto* brightness = new SliderField(tx("Checkerboard brightness"), 0.0, 1.0, 0.75, 2, false, page);
    brightness->setObjectName(QStringLiteral("checkerBrightness"));
    brightness->setContentsMargins(26, 0, 0, 0);
    brightness->setValue(m_settings.checkerBrightness);
    brightness->onChanged = [this](double value) {
        m_settings.checkerBrightness = value;
        changed();
    };
    auto* solidRow = new QHBoxLayout;
    auto* solid = new QRadioButton(tx("A single color"), page);
    solid->setObjectName(QStringLiteral("transparencySolid"));
    auto* solidSwatch = new ColorButton(page);
    solidSwatch->setObjectName(QStringLiteral("transparencyColor"));
    solidSwatch->setColor(m_settings.transparencyColor);
    solidSwatch->setToolTip(tx("Choose the color for transparent areas"));
    solidSwatch->setAccessibleName(tx("Color for transparent areas"));
    solidRow->addWidget(solid);
    solidRow->addWidget(solidSwatch);
    solidRow->addStretch(1);
    const auto syncTransparency = [=, this] {
        const bool on = m_settings.solidTransparency;
        brightnessLabel->setEnabled(!on);
        brightness->setEnabled(!on);
        solidSwatch->setEnabled(on);
    };
    (m_settings.solidTransparency ? solid : checkerboard)->setChecked(true);
    syncTransparency();
    connect(solid, &QRadioButton::toggled, this, [this, syncTransparency](bool on) {
        m_settings.solidTransparency = on;
        syncTransparency();
        changed();
    });
    connect(solidSwatch, &QAbstractButton::clicked, this, [this, solidSwatch] {
        ColorDialog dialog(tx("Color for transparent areas"), m_settings.transparencyColor, {}, this);
        if (dialog.exec() == QDialog::Accepted) {
            QColor c = dialog.color();
            c.setAlpha(255);
            m_settings.transparencyColor = c;
            solidSwatch->setColor(c);
            changed();
        }
    });
    v->addWidget(checkerboard);
    v->addWidget(brightnessLabel);
    v->addWidget(brightness);
    v->addLayout(solidRow);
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
    scroll->setProperty("flat", true);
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

// --- Updates -----------------------------------------------------------------------------------

QWidget* SettingsDialog::buildUpdatesPage() {
    auto* page = new QWidget;
    page->setObjectName(QStringLiteral("updatesPage"));
    auto* v = pageLayout(page);
    const QString name = QString::fromUtf8(build::kProjectName);
    // DEVIATION: the original installs its updates with its own installer and offers beta
    // versions as a check box; here the channels are Release and Nightly.
    QString how;
    switch (installKind()) {
    case InstallKind::AppImage:
        how = tx("This AppImage updates itself: after you agree, it downloads the new version, checks its signature and replaces its own file.");
        break;
    case InstallKind::Package: {
        const QString command = packageUpdateCommand();
        how = command.isEmpty()
                  ? tx("%1 was installed with your package manager, which also installs its updates. %1 only tells you when a new version is out.").arg(name)
                  : tx("%1 was installed with your package manager, which also installs its updates (for example with “%2”). %1 only tells you when a new version is out.")
                        .arg(name, command);
        break;
    }
    case InstallKind::Portable:
        how = tx("This portable edition tells you when a new version is out; you download it from the release page.");
        break;
    case InstallKind::OwnBuild:
        how = tx("This is a build of its own (version %1): it does not look for updates by itself. Install a release or nightly build to get updates.")
                  .arg(QString::fromUtf8(build::kVersion));
        break;
    }
    v->addWidget(note(how, page));
    v->addSpacing(6);

    auto* automatic = new QCheckBox(tx("Check for updates automatically"), page);
    automatic->setObjectName(QStringLiteral("checkForUpdates"));
    automatic->setChecked(m_settings.checkForUpdates.value_or(false));
    connect(automatic, &QCheckBox::toggled, this, [this](bool on) {
        m_settings.checkForUpdates = on;
        changed();
    });
    v->addWidget(automatic);

    auto* channelRow = new QHBoxLayout;
    channelRow->addWidget(new QLabel(tx("Channel:"), page));
    auto* channel = new QComboBox(page);
    channel->setObjectName(QStringLiteral("updateChannel"));
    channel->addItems({tx("Release"), tx("Nightly")});
    channel->setCurrentIndex(m_settings.updateChannel == UpdateChannel::Nightly ? 1 : 0);
    connect(channel, &QComboBox::currentIndexChanged, this, [this](int index) {
        m_settings.updateChannel = index == 1 ? UpdateChannel::Nightly : UpdateChannel::Release;
        changed();
    });
    channelRow->addWidget(channel);
    channelRow->addStretch(1);
    v->addLayout(channelRow);
    v->addWidget(note(tx("Release: stable versions for everyday use. Nightly: a daily build with the newest features and possibly new bugs. A switch to Release takes effect with the first release that is newer than this build."),
                      page));
    v->addSpacing(6);

    auto* row = new QHBoxLayout;
    auto* checkNow = new QPushButton(tx("Check Now"), page);
    checkNow->setObjectName(QStringLiteral("checkUpdatesNow"));
    auto* show = new QPushButton(tx("Show Update"), page);
    show->setObjectName(QStringLiteral("showUpdate"));
    auto* status = new QLabel(page);
    status->setObjectName(QStringLiteral("updateCheckStatus"));
    status->setWordWrap(true);
    row->addWidget(checkNow);
    row->addWidget(show);
    row->addWidget(status, 1);
    v->addLayout(row);
    Updater* updater = m_hooks.updater;
    auto refresh = [updater, checkNow, show, status, name] {
        const Updater::State state = updater ? updater->state() : Updater::State::Idle;
        checkNow->setEnabled(updater && !updater->busy());
        show->setVisible(updater && updater->available() &&
                         (state == Updater::State::Available || state == Updater::State::Failed ||
                          state == Updater::State::Installed || state == Updater::State::Downloading));
        QString text;
        switch (state) {
        case Updater::State::Checking:
            text = tx("Checking for updates …");
            break;
        case Updater::State::UpToDate:
            text = tx("✔ %1 is up to date.").arg(name);
            break;
        case Updater::State::Available:
        case Updater::State::Downloading:
            text = tx("Version %1 is available.").arg(updater->available()->version);
            break;
        case Updater::State::Installed:
            text = tx("The update is installed and runs from the next start of %1.").arg(name);
            break;
        case Updater::State::Failed:
            text = updater->error();
            break;
        case Updater::State::Idle: {
            const QDateTime last = Updater::lastCheck();
            text = last.isValid() ? tx("Last checked: %1").arg(QLocale().toString(last.toLocalTime(), QLocale::ShortFormat))
                                  : tx("Not checked yet.");
            break;
        }
        }
        status->setText(text);
    };
    refresh();
    if (updater) {
        connect(updater, &Updater::stateChanged, status, refresh);
    }
    connect(checkNow, &QPushButton::clicked, this, [this] {
        if (m_hooks.checkForUpdates) {
            m_hooks.checkForUpdates(m_settings.updateChannel);
        }
    });
    connect(show, &QPushButton::clicked, this, [this] {
        if (m_hooks.showUpdate) {
            m_hooks.showUpdate();
        }
    });
    v->addSpacing(6);
    v->addWidget(infoNote(tx("To look for updates, %1 downloads a small file from the GitHub release page of the channel. Nothing about you or your images is sent.")
                              .arg(name),
                          page));
    v->addStretch(1);
    return page;
}

// --- Plugins -----------------------------------------------------------------------------------

QWidget* SettingsDialog::buildPluginsPage() {
    using plugins::PluginManager;
    using plugins::PluginRecord;
    auto* page = new QWidget;
    page->setObjectName(QStringLiteral("pluginsPage"));
    auto* v = pageLayout(page);
    const QString name = QString::fromUtf8(build::kProjectName);
    v->addWidget(note(tx("Plugins add effects, file formats, tools and more to %1. They run inside %1 with your rights: only install plugins from sources you trust.")
                          .arg(name),
                      page));

    const std::vector<PluginRecord> none;
    const std::vector<PluginRecord>& records = m_hooks.plugins ? m_hooks.plugins->plugins() : none;
    auto* restart = infoNote(tx("Changes take effect when %1 is started again.").arg(name), page,
                             QStringLiteral("pluginsRestartNote"));
    restart->setVisible(false);

    auto* scroll = new QScrollArea(page);
    scroll->setObjectName(QStringLiteral("pluginList"));
    scroll->setProperty("flat", true);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    auto* content = new QWidget;
    auto* cv = new QVBoxLayout(content);
    cv->setContentsMargins(0, 0, 8, 0);
    cv->setSpacing(8);
    if (records.empty()) {
        cv->addWidget(infoNote(tx("No plugins are installed. Install one with “Install Plugin…”, or put it into the plugin folder and start %1 again.").arg(name),
                               content, QStringLiteral("noPlugins")));
    }
    const QString danger = Theme::color(&tokens::ThemeColors::danger).name();
    for (const PluginRecord& record : records) {
        auto* card = new QFrame(content);
        card->setObjectName(QStringLiteral("infoCard"));
        card->setProperty("pluginId", record.id);
        auto* grid = new QGridLayout(card);
        grid->setContentsMargins(14, 10, 14, 10);
        grid->setHorizontalSpacing(16);
        grid->setVerticalSpacing(4);
        grid->setColumnStretch(0, 1);
        auto* title = new QLabel(record.version.isEmpty() ? record.name : QStringLiteral("%1 %2").arg(record.name, record.version), card);
        title->setFont(Theme::font(tokens::font::sizeBody, tokens::font::weightSemibold));
        title->setTextFormat(Qt::PlainText);
        grid->addWidget(title, 0, 0);
        auto* status = new QLabel(plugins::statusText(record.status), card);
        status->setObjectName(QStringLiteral("pluginStatus"));
        status->setProperty("role", "secondary");
        grid->addWidget(status, 0, 1, Qt::AlignRight);
        int row = 1;
        auto addLine = [&](const QString& text, bool secondary, const QString& objectName = {}) {
            auto* label = new QLabel(text, card);
            label->setObjectName(objectName);
            label->setWordWrap(true);
            label->setTextFormat(Qt::PlainText);
            label->setTextInteractionFlags(Qt::TextSelectableByMouse);
            if (secondary) {
                label->setProperty("role", "secondary");
            }
            grid->addWidget(label, row++, 0, 1, 2);
            return label;
        };
        QStringList facts{record.id};
        if (!record.author.isEmpty()) {
            facts << record.author;
        }
        if (!record.license.isEmpty()) {
            facts << record.license;
        }
        facts << (record.system ? tx("installed for all users") : tx("installed for you"));
        if (!record.catalog.isEmpty()) {
            facts << (QUrl(record.catalog) == PluginSources::officialCatalog() ? tx("from the official catalog")
                                                                              : tx("from the catalog %1").arg(record.catalog));
        } else if (!record.repository.isEmpty()) {
            facts << tx("from github.com/%1 (not reviewed)").arg(record.repository);
        }
        if (record.closedSource) {
            facts << tx("source code not public");
        }
        addLine(facts.join(QStringLiteral(" · ")), true);
        if (!record.description.isEmpty()) {
            addLine(record.description, false);
        }
        if (!record.contributions.isEmpty()) {
            addLine(tx("Adds %1.").arg(record.contributions), true, QStringLiteral("pluginContributions"));
        }
        if (!record.error.isEmpty()) {
            QLabel* error = addLine(record.error, false, QStringLiteral("pluginError"));
            if (record.status == PluginRecord::Status::Failed || record.status == PluginRecord::Status::Incompatible ||
                record.status == PluginRecord::Status::DisabledAfterCrash || record.status == PluginRecord::Status::Blocked) {
                error->setStyleSheet(QStringLiteral("color: %1;").arg(danger));
            }
        }
        for (const plugins::DeprecatedUse& use : record.deprecated) {
            QString text;
            if (use.releasesLeft == 1) {
                text = tx("⚠ Uses %1, which is deprecated and can be removed after the next stable release.").arg(use.name);
            } else if (use.releasesLeft > 1) {
                text = tx("⚠ Uses %1, which is deprecated and can be removed after %2 more stable releases.")
                           .arg(use.name)
                           .arg(use.releasesLeft);
            } else {
                text = tx("⚠ Uses %1, which is deprecated and will be removed in a coming version.").arg(use.name);
            }
            if (!use.replacement.isEmpty()) {
                text += u' ' + tx("Use %1 instead.").arg(use.replacement);
            }
            text += u' ' + tx("The author of the plugin should update it.");
            addLine(text, false, QStringLiteral("pluginDeprecated"));
        }
        auto* actions = new QHBoxLayout;
        if (record.status != PluginRecord::Status::Off) {
            auto* enabled = new QCheckBox(tx("Turned on"), card);
            enabled->setObjectName(QStringLiteral("pluginEnabled"));
            enabled->setChecked(PluginManager::isEnabled(record.id) && !PluginManager::crashed(record.id) &&
                                record.status != PluginRecord::Status::Blocked);
            enabled->setEnabled(record.status != PluginRecord::Status::Blocked);
            const QString id = record.id;
            connect(enabled, &QCheckBox::toggled, this, [id, restart](bool on) {
                PluginManager::setEnabled(id, on);
                restart->setVisible(true);
            });
            actions->addWidget(enabled);
        }
        actions->addStretch(1);
        if (const auto update = m_hooks.pluginUpdates.find(record.id);
            update != m_hooks.pluginUpdates.end() && m_hooks.pluginSources) {
            auto* button = new QPushButton(tx("Update to %1").arg(update->second.version), card);
            button->setObjectName(QStringLiteral("pluginUpdate"));
            button->setProperty("primary", true);
            const PluginUpdate pluginUpdate = update->second;
            connect(button, &QPushButton::clicked, this, [this, pluginUpdate, button] {
                button->setEnabled(false);
                QPointer<QPushButton> guard(button);
                auto done = [guard](bool ok) {
                    if (guard && !ok) {
                        guard->setEnabled(true);
                    }
                };
                if (pluginUpdate.fromCatalog) {
                    installFromCatalog(*pluginUpdate.fromCatalog, done);
                } else if (pluginUpdate.fromRepository) {
                    installFromRepository(pluginUpdate.fromRepository->repository, done);
                }
            });
            actions->addWidget(button);
        }
        // Plugins installed for this user in their own folder can be removed here.
        const QString userDir = QDir::cleanPath(PluginManager::userDirectory());
        if (QFileInfo(record.directory).absolutePath() == userDir &&
            QFileInfo::exists(record.directory + QStringLiteral("/manifest.json"))) {
            auto* remove = new QPushButton(tx("Remove"), card);
            remove->setObjectName(QStringLiteral("pluginRemove"));
            const QString directory = record.directory;
            const QString pluginName = record.name;
            connect(remove, &QPushButton::clicked, this, [this, directory, pluginName, remove, restart, card] {
                if (showMessage(this, tx("Remove Plugin"), tx("Remove the plugin %1? It is moved to the trash.").arg(pluginName),
                                {tx("Remove"), tx("Cancel")}, 1) != 0) {
                    return;
                }
                QString error;
                if (!plugins::removePluginFolder(directory, &error)) {
                    showError(this, tx("The plugin could not be removed"), error);
                    return;
                }
                remove->setEnabled(false);
                card->setEnabled(false);
                restart->setVisible(true);
            });
            actions->addWidget(remove);
        }
        grid->addLayout(actions, row++, 0, 1, 2);
        cv->addWidget(card);
    }
    cv->addStretch(1);
    scroll->setWidget(content);
    v->addWidget(scroll, 1);
    v->addWidget(restart);

    auto* buttons = new QHBoxLayout;
    auto* folder = new QPushButton(lineIcon(QStringLiteral("open")), tx("Open Plugin Folder"), page);
    folder->setObjectName(QStringLiteral("openPluginFolder"));
    connect(folder, &QPushButton::clicked, this, [] {
        const QString dir = PluginManager::userDirectory();
        QDir().mkpath(dir);
        QDesktopServices::openUrl(QUrl::fromLocalFile(dir));
    });
    buttons->addWidget(folder);
    auto* install = new QPushButton(lineIcon(QStringLiteral("plugin")), tx("Install Plugin…"), page);
    install->setObjectName(QStringLiteral("installPlugin"));
    connect(install, &QPushButton::clicked, this, [this] {
        const QString file = QFileDialog::getOpenFileName(this, tx("Install Plugin"), QDir::homePath(),
                                                          tx("Plugins (*.zenplugin)"));
        if (!file.isEmpty()) {
            installPlugin(file);
        }
    });
    buttons->addWidget(install);
    if (m_hooks.pluginSources) {
        auto* fromRepository = new QPushButton(lineIcon(QStringLiteral("link")), tx("Install from Repository…"), page);
        fromRepository->setObjectName(QStringLiteral("installFromRepository"));
        connect(fromRepository, &QPushButton::clicked, this, [this] {
            PluginRepositoryDialog dialog(*m_hooks.pluginSources, this);
            if (dialog.exec() != QDialog::Accepted) {
                return;
            }
            if (dialog.catalogChoice()) {
                installFromCatalog(*dialog.catalogChoice());
            } else {
                installFromRepository(dialog.repository());
            }
        });
        buttons->addWidget(fromRepository);
    }
    buttons->addStretch(1);
    v->addLayout(buttons);
    m_pluginsBusy = new QLabel(page);
    m_pluginsBusy->setObjectName(QStringLiteral("pluginsBusy"));
    m_pluginsBusy->setProperty("role", "secondary");
    m_pluginsBusy->setWordWrap(true);
    m_pluginsBusy->setVisible(false);
    v->addWidget(m_pluginsBusy);
    m_pluginsRestartNote = restart;
    return page;
}

bool SettingsDialog::installPlugin(const QString& file, const PluginOrigin& origin) {
    const plugins::PackageInfo info = plugins::inspectPackage(file);
    if (!info.error.isEmpty()) {
        showError(this, tx("The plugin could not be installed"), info.error);
        return false;
    }
    if (origin.catalog && (info.id != origin.catalog->plugin.id || info.version != origin.catalog->version.version)) {
        showError(this, tx("The plugin could not be installed"),
                  tx("The downloaded plugin is %1 %2, but the catalog lists %3 %4.")
                      .arg(info.id, info.version, origin.catalog->plugin.id, origin.catalog->version.version));
        return false;
    }
    const QString root = plugins::PluginManager::userDirectory();
    const QString folder = QDir(root).filePath(info.id);
    const QString program = QString::fromUtf8(build::kProjectName);
    const bool replaces = QFileInfo::exists(folder);
    if (origin.catalog || !origin.repository.isEmpty()) {
        QStringList facts{info.name + u' ' + info.version};
        if (!info.author.isEmpty()) {
            facts << tx("by %1").arg(info.author);
        }
        if (!info.license.isEmpty()) {
            facts << info.license;
        }
        const QString plugin = facts.join(QStringLiteral(" · "));
        QStringList text;
        if (origin.catalog && origin.catalog->official) {
            text << tx("Install %1 from the official catalog?").arg(plugin);
            text << (origin.catalog->plugin.closedSource
                         ? tx("The maintainers of %1 reviewed this version. Its source code is not public, so only the plugin itself could be checked, which cannot rule out every problem.").arg(program)
                         : tx("The maintainers of %1 reviewed this version and its source code.").arg(program));
        } else if (origin.catalog) {
            text << tx("Install %1 from the catalog %2?").arg(plugin, origin.catalog->catalogName);
            text << tx("The maintainers of %1 do not review this catalog: only install plugins from sources you trust.").arg(program);
            if (origin.catalog->plugin.closedSource) {
                text << tx("Its source code is not public.");
            }
        } else {
            text << tx("Install %1 from github.com/%2?").arg(plugin, origin.repository);
            text << tx("Nobody has reviewed this plugin, and its later releases are offered as updates without a review either: only install plugins from sources you trust.");
        }
        text << tx("Plugins run inside %1 with your rights.").arg(program);
        if (replaces) {
            text << tx("It replaces the installed version.");
        }
        if (showMessage(this, tx("Install Plugin"), text.join(QStringLiteral("\n\n")), {tx("Install"), tx("Cancel")}, 1) != 0) {
            return false;
        }
    } else if (replaces &&
               showMessage(this, tx("Install Plugin"),
                           tx("The plugin %1 is already installed. Replace it with version %2?").arg(info.name, info.version),
                           {tx("Replace"), tx("Cancel")}, 1) != 0) {
        return false;
    }
    QFile packed(file);
    QCryptographicHash hash(QCryptographicHash::Sha256);
    if (packed.open(QIODevice::ReadOnly)) {
        hash.addData(&packed);
    }
    QDir().mkpath(root);
    QString error;
    if (!plugins::installPackage(file, root, &error)) {
        showError(this, tx("The plugin could not be installed"), error);
        return false;
    }
    plugins::PluginSource source;
    source.repository = origin.catalog ? origin.catalog->plugin.repository : origin.repository;
    source.catalog = origin.catalog ? origin.catalog->catalog.toString() : QString();
    source.sha256 = QString::fromLatin1(hash.result().toHex());
    source.closedSource = origin.catalog && origin.catalog->plugin.closedSource;
    plugins::writeSource(folder, source);
    plugins::PluginManager::setEnabled(info.id, true);
    if (m_pluginsRestartNote) {
        m_pluginsRestartNote->setVisible(true);
    }
    return true;
}

void SettingsDialog::setPluginsBusy(const QString& text) {
    if (m_pluginsBusy) {
        m_pluginsBusy->setText(text);
        m_pluginsBusy->setVisible(!text.isEmpty());
    }
}

void SettingsDialog::installFromRepository(const QString& repository, std::function<void(bool)> done) {
    auto finish = [this, done](bool ok) {
        setPluginsBusy({});
        if (done) {
            done(ok);
        }
    };
    if (!m_hooks.pluginSources) {
        finish(false);
        return;
    }
    setPluginsBusy(tx("Downloading the plugin from %1…").arg(repository));
    QPointer<SettingsDialog> self(this);
    PluginSources* sources = m_hooks.pluginSources;
    sources->latestRelease(repository, [self, sources, finish](std::optional<PluginRelease> release, const QString& error) {
        if (!self) {
            return;
        }
        if (!release) {
            showError(self, tx("The plugin could not be installed"), error);
            finish(false);
            return;
        }
        auto dir = std::make_shared<QTemporaryDir>();
        const QString file = dir->filePath(release->assetName);
        sources->download(*release, file, [self, dir, file, repo = release->repository, finish](const QString& downloadError, const QByteArray&) {
            if (!self) {
                return;
            }
            if (!downloadError.isEmpty()) {
                showError(self, tx("The plugin could not be installed"), downloadError);
                finish(false);
                return;
            }
            finish(self->installPlugin(file, PluginOrigin{repo, std::nullopt}));
        });
    });
}

void SettingsDialog::installFromCatalog(const CatalogChoice& choice, std::function<void(bool)> done) {
    auto finish = [this, done](bool ok) {
        setPluginsBusy({});
        if (done) {
            done(ok);
        }
    };
    if (!m_hooks.pluginSources) {
        finish(false);
        return;
    }
    setPluginsBusy(tx("Downloading %1 %2…").arg(choice.plugin.name, choice.version.version));
    QPointer<SettingsDialog> self(this);
    auto dir = std::make_shared<QTemporaryDir>();
    const QString file = dir->filePath(choice.plugin.id + QStringLiteral(".zenplugin"));
    m_hooks.pluginSources->download(choice.version.package, choice.version.sha256, file,
                                    [self, dir, file, choice, finish](const QString& error) {
                                        if (!self) {
                                            return;
                                        }
                                        if (!error.isEmpty()) {
                                            showError(self, tx("The plugin could not be installed"), error);
                                            finish(false);
                                            return;
                                        }
                                        finish(self->installPlugin(file, PluginOrigin{{}, choice}));
                                    });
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
    v->addWidget(infoNote(profile.isEmpty() ? tx("The active image has no embedded color profile (sRGB).")
                                            : tx("Color profile of the active image: %1").arg(profile),
                          page));
    const DisplayProfile display = m_hooks.displayProfile ? m_hooks.displayProfile() : DisplayProfile{};
    QString displayText;
    if (display.fromSystem()) {
        displayText = tx("Screen color profile: %1").arg(display.description);
    } else if (!display.problem.isEmpty()) {
        displayText = tx("Screen color profile: %1 – %2").arg(display.description, display.problem);
    } else {
        displayText = tx("No color profile is assigned to the screen; %1 assumes sRGB. A profile can be assigned in the system settings under “Color”.")
                          .arg(QString::fromUtf8(build::kProjectName));
    }
    v->addWidget(infoNote(displayText, page, QStringLiteral("displayProfileNote")));
    v->addWidget(infoNote(tx("HDR and wide color gamut displays are not supported."), page));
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
    // Plain value: the same in English and in the user interface
    auto same = [](const char* label, const QString& value) { return DiagnosticRow{label, value, value}; };
    // Translatable value: the English text is copied, the translation is shown
    auto both = [](const char* label, const char* english, const QString& shown) {
        return DiagnosticRow{label, QString::fromUtf8(english), shown};
    };
    auto yesNoRow = [&](const char* label, bool on) { return on ? both(label, "Yes", tx("Yes")) : both(label, "No", tx("No")); };
    const DisplayProfile display = m_hooks.displayProfile ? m_hooks.displayProfile() : DisplayProfile{};
    DiagnosticRow displayRow = display.description.isEmpty()
                                   ? both(trNoop("Display profile"), "sRGB (assumed)", tx("sRGB (assumed)"))
                                   : same(trNoop("Display profile"), display.description);
    if (!display.description.isEmpty() && !display.problem.isEmpty()) {
        displayRow.value += QStringLiteral(" (unsupported)");
        displayRow.shown += QStringLiteral(" (") + tx("unsupported") + QLatin1Char(')');
    }
    const QString scheme = QStringLiteral("%1, %2")
                               .arg(Theme::kind() == ThemeKind::Dark ? QStringLiteral("dark") : QStringLiteral("light"),
                                    m_settings.accent.isEmpty() ? QStringLiteral("system accent")
                                                                : m_settings.accent + QStringLiteral(" accent"));
    m_diagnostics = {
        {trNoop("Application"),
         {same(trNoop("Version"), QStringLiteral("%1 %2").arg(QString::fromUtf8(build::kProjectName),
                                                      QString::fromUtf8(build::kVersion))),
          same(trNoop("Qt version"), QString::fromLatin1(qVersion())),
          portable ? both(trNoop("Install type"), "Portable", tx("Portable")) : both(trNoop("Install type"), "Installed", tx("Installed")),
          same(trNoop("Application directory"), appDir), same(trNoop("Current directory"), QDir::currentPath())}},
        {trNoop("System"),
         {DiagnosticRow{trNoop("Current date and time"), QDateTime::currentDateTime().toString(Qt::ISODate),
                        QLocale().toString(QDateTime::currentDateTime(), QLocale::ShortFormat)},
          same(trNoop("Operating system"), QSysInfo::prettyProductName()),
          same(trNoop("Kernel"), QSysInfo::kernelType() + u' ' + QSysInfo::kernelVersion()),
          same(trNoop("CPU architecture"), QSysInfo::currentCpuArchitecture()),
          same(trNoop("CPU threads"), QString::number(std::max(1u, std::thread::hardware_concurrency())))}},
        {trNoop("Display and settings"),
         {same(trNoop("Language"), m_settings.language), same(trNoop("Platform"), QGuiApplication::platformName()),
          same(trNoop("UI Scaling"), QStringLiteral("%1x (%2 DPI)").arg(dpr, 0, 'f', 2).arg(dpi, 0, 'f', 0)),
          same(trNoop("Color scheme"), scheme), yesNoRow(trNoop("Animations"), m_settings.animations),
          yesNoRow(trNoop("Translucent Windows"), m_settings.translucentWindows),
          yesNoRow(trNoop("Pen pressure"), m_settings.tabletPressure),
          yesNoRow(trNoop("Color management"), m_settings.colorManagement), displayRow}},
    };

    auto* scroll = new QScrollArea(page);
    scroll->setObjectName(QStringLiteral("diagnostics"));
    scroll->setProperty("flat", true);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    auto* content = new QWidget;
    auto* cv = new QVBoxLayout(content);
    cv->setContentsMargins(0, 0, 8, 0);
    cv->setSpacing(6);
    for (const DiagnosticGroup& group : m_diagnostics) {
        cv->addWidget(sectionTitle(tx(group.title), content));
        auto* card = new QFrame(content);
        card->setObjectName(QStringLiteral("infoCard"));
        auto* grid = new QGridLayout(card);
        grid->setContentsMargins(14, 10, 14, 10);
        grid->setHorizontalSpacing(16);
        grid->setVerticalSpacing(7);
        grid->setColumnMinimumWidth(0, 170);
        grid->setColumnStretch(1, 1);
        int row = 0;
        for (const DiagnosticRow& r : group.rows) {
            auto* label = new QLabel(tx(r.label), card);
            label->setProperty("role", "secondary");
            auto* value = new QLabel(r.shown, card);
            value->setWordWrap(true);
            value->setTextInteractionFlags(Qt::TextSelectableByMouse);
            grid->addWidget(label, row, 0, Qt::AlignTop);
            grid->addWidget(value, row, 1, Qt::AlignTop);
            ++row;
        }
        cv->addWidget(card);
        cv->addSpacing(6);
    }
    cv->addStretch(1);
    scroll->setWidget(content);
    v->addWidget(scroll, 1);

    auto* buttons = new QHBoxLayout;
    auto* copy = new QPushButton(lineIcon(QStringLiteral("copy")), tx("Copy to Clipboard"), page);
    copy->setObjectName(QStringLiteral("copyDiagnostics"));
    copy->setToolTip(tx("Copies the information in English, for bug reports."));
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
    for (const DiagnosticGroup& group : m_diagnostics) {
        if (!text.isEmpty()) {
            text += u'\n';
        }
        text += QStringLiteral("[%1]\n").arg(QString::fromUtf8(group.title));
        for (const DiagnosticRow& r : group.rows) {
            text += QStringLiteral("%1\t%2\n").arg(QString::fromUtf8(r.label), r.value);
        }
    }
    return text;
}

} // namespace zen::ui
