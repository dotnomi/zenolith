// SPDX-License-Identifier: GPL-3.0-or-later
#include <zen/ui/Shell.h>

#include <zen/core/Hatch.h>

#include <zen/core/Compositor.h>
#include <zen/tools/ToolRegistry.h>
#include <zen/tools/ZoomLevels.h>
#include <zen/ui/ActionCatalog.h>
#include <zen/ui/BuildInfo.h>
#include <zen/ui/LineIcon.h>
#include <zen/ui/LogoGeometry.h>
#include <zen/ui/Theme.h>
#include <zen/ui/Widgets.h>

#include <zen/render/CanvasView.h>
#include <zen/ui/Translate.h>

#include <QAction>
#include <QButtonGroup>
#include <QFontComboBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLocale>
#include <QMenu>
#include <QMenuBar>
#include <QMouseEvent>
#include <QScrollArea>
#include <QScrollBar>
#include <QIcon>
#include <QPainter>
#include <QPainterPath>
#include <QSlider>
#include <QPushButton>
#include <QToolButton>
#include <QWidgetAction>
#include <QVBoxLayout>
#include <QWindow>

#include <cmath>

namespace zen::ui {

using tokens::ThemeColors;
namespace m = tokens::metrics;

namespace {

QColor themed(Theme::ColorToken token) { return Theme::color(token); }

/// Application logo: ensō (open circle drawn with one brush stroke) with a stone in the middle.
/// Geometry from zen/ui/LogoGeometry.h.
/// Variant by size: fine fringes from 64 px, bolder below, with a larger gap below 32 px.
void paintLogo(QPainter& p, const QRectF& r, const logo::Variant* variant = nullptr) {
    const logo::Variant& v = variant                            ? *variant
                             : r.width() >= logo::kLargeFromPx  ? logo::kLarge
                             : r.width() >= logo::kMediumFromPx ? logo::kMedium
                                                                : logo::kSmall;
    p.save();
    p.setRenderHint(QPainter::Antialiasing);
    p.translate(r.topLeft());
    p.scale(r.width() / 64.0, r.height() / 64.0);
    p.setPen(Qt::NoPen);
    p.setBrush(logo::kStroke);
    p.drawPath(LineIcon::parsePath(v.enso));
    if (!v.shadow.isEmpty()) { // soft shadow: the stone rests on the surface
        QRadialGradient shadow(0.5, 0.5, 0.5);
        shadow.setCoordinateMode(QGradient::ObjectBoundingMode);
        const qreal stops[3] = {0, 0.6, 1};
        for (int i = 0; i < 3; ++i) {
            QColor c = logo::kShadow;
            c.setAlphaF(float(logo::kShadowAlpha[i]));
            shadow.setColorAt(stops[i], c);
        }
        p.setBrush(shadow);
        p.drawEllipse(v.shadow);
    }
    QLinearGradient stone(v.gradientStart, v.gradientEnd);
    stone.setColorAt(0, logo::kStoneLight);
    stone.setColorAt(0.45, logo::kStoneMid);
    stone.setColorAt(1, logo::kStoneDark);
    p.setBrush(stone);
    p.drawPath(LineIcon::parsePath(v.stone));
    p.restore();
}

class LogoWidget : public QWidget {
public:
    explicit LogoWidget(QWidget* parent) : QWidget(parent) {
        setFixedSize(32, 24);
        setAttribute(Qt::WA_TransparentForMouseEvents);
    }

protected:
    void paintEvent(QPaintEvent* /*event*/) override {
        QPainter p(this);
        // Same look as the icon in the taskbar and the app menu (the small variant with its bolder
        // stroke and wider gap is meant for 16 px icons).
        paintLogo(p, QRectF(0, 0, 24, 24), &logo::kMedium);
    }
};

QWidget* windowOf(QWidget* w) { return w->window(); }

} // namespace

void paintAppLogo(QPainter& painter, const QRectF& rect) { paintLogo(painter, rect); }

QIcon appIcon() {
    QIcon icon;
    for (int size : {16, 22, 24, 32, 48, 64, 128, 256}) {
        QPixmap pixmap(size, size);
        pixmap.fill(Qt::transparent);
        QPainter p(&pixmap);
        paintLogo(p, QRectF(0, 0, size, size));
        p.end();
        icon.addPixmap(pixmap);
    }
    return icon;
}

QString formatZoom(double scale) {
    const double percent = scale * 100.0;
    QLocale locale;
    // Whole percentages without decimals, otherwise up to two (e.g. "6.25 %").
    QString text = std::abs(percent - std::round(percent)) < 0.005 ? locale.toString(qRound64(percent))
                                                                     : locale.toString(percent, 'f', 2);
    if (text.contains(locale.decimalPoint())) {
        while (text.endsWith(u'0')) {
            text.chop(1);
        }
        if (text.endsWith(locale.decimalPoint())) {
            text.chop(1);
        }
    }
    return text + QStringLiteral(" %");
}

// --- TitleBar ---------------------------------------------------------------------------------

TitleBar::TitleBar(ActionCatalog& actions, bool clientSideDecorations, QWidget* parent)
    : QWidget(parent), m_csd(clientSideDecorations), m_menuBar(new QMenuBar(this)), m_rightGroup(new QWidget(this)) {
    setFixedHeight(m::titleBarHeight);
    setAutoFillBackground(false);
    auto* layout = new QHBoxLayout(this);
    layout->setContentsMargins(12, 0, 10, 0);
    layout->setSpacing(0);

    layout->addWidget(new LogoWidget(this));
    m_menuBar->setNativeMenuBar(false);
    m_menuBar->setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Fixed);
    actions.populateMenuBar(m_menuBar);
    layout->addWidget(m_menuBar, 0, Qt::AlignVCenter);
    layout->addStretch(1);

    auto* right = new QHBoxLayout(m_rightGroup);
    right->setContentsMargins(0, 0, 0, 0);
    right->setSpacing(2);
    // Window toggles: flat buttons without a group background; open windows are highlighted.
    auto* windows = new QWidget(m_rightGroup);
    windows->setObjectName(QStringLiteral("windowToggles"));
    auto* windowsLayout = new QHBoxLayout(windows);
    windowsLayout->setContentsMargins(0, 0, 0, 0);
    windowsLayout->setSpacing(2);
    for (const char* id : {"WIN-TOOLS", "WIN-HIST", "WIN-LAYERS", "WIN-COLORS"}) {
        const QString sid = QString::fromLatin1(id);
        QAction* a = actions.action(sid);
        const auto spec = std::ranges::find_if(ActionCatalog::actionSpecs(),
                                               [&](const ActionSpec& s) { return s.id == sid; });
        auto* button = new IconButton(spec->icon, IconButton::Variant::Ghost, windows);
        button->setButtonSize(30);
        button->setIconSize(15);
        button->setAction(a);
        windowsLayout->addWidget(button);
    }
    // Buttons of plugins come after the panel toggles.
    for (const ActionCatalog::ExtraAction& extra : actions.extraActions()) {
        if (extra.titleBar) {
            auto* button = new IconButton(extra.spec.icon, IconButton::Variant::Ghost, windows);
            button->setObjectName(extra.spec.id);
            button->setButtonSize(30);
            button->setIconSize(15);
            button->setAction(actions.action(extra.spec.id));
            windowsLayout->addWidget(button);
        }
    }
    right->addWidget(windows);
    // Show all panels again and dock them at their fixed position
    auto* resetPanels = new IconButton(QStringLiteral("reset"), IconButton::Variant::Ghost, m_rightGroup);
    resetPanels->setObjectName(QStringLiteral("resetPanels"));
    resetPanels->setButtonSize(30);
    resetPanels->setIconSize(15);
    resetPanels->setAction(actions.action(QStringLiteral("WIN-RESET")));
    right->addSpacing(2);
    right->addWidget(resetPanels);
    right->addSpacing(10);

    // Update available (zen/ui/Update.h): accent button in front of Settings, hidden otherwise
    m_update = new QPushButton(tx("Update"), m_rightGroup);
    m_update->setObjectName(QStringLiteral("updateButton"));
    m_update->setProperty("primary", true);
    m_update->setFixedHeight(26);
    m_update->setCursor(Qt::PointingHandCursor);
    m_update->setFocusPolicy(Qt::NoFocus);
    m_update->setVisible(false);
    connect(m_update, &QPushButton::clicked, this, &TitleBar::updateClicked);
    right->addWidget(m_update, 0, Qt::AlignVCenter);
    right->addSpacing(6);

    auto* settings = new IconButton(QStringLiteral("settings"), IconButton::Variant::Ghost, m_rightGroup);
    settings->setButtonSize(30);
    settings->setIconSize(17);
    settings->setAction(actions.action(QStringLiteral("WIN-SETTINGS")));
    right->addWidget(settings);

    auto* help = new IconButton(QStringLiteral("help"), IconButton::Variant::Ghost, m_rightGroup);
    help->setButtonSize(30);
    help->setIconSize(17);
    help->setToolTip(tx("Help"));
    help->setAccessibleName(tx("Help"));
    QMenu* helpMenu = actions.createHelpMenu(help);
    connect(help, &QAbstractButton::clicked, help,
            [help, helpMenu] { helpMenu->popup(help->mapToGlobal(QPoint(help->width() - helpMenu->sizeHint().width(), help->height() + 4))); });
    right->addWidget(help);

    if (m_csd) {
        right->addSpacing(14);
        auto* minimize = new IconButton(QStringLiteral("minimize"), IconButton::Variant::Window, m_rightGroup);
        m_maximize = new IconButton(QStringLiteral("maximize"), IconButton::Variant::Window, m_rightGroup);
        auto* close = new IconButton(QStringLiteral("close"), IconButton::Variant::Window, m_rightGroup);
        minimize->setToolTip(tx("Minimize"));
        m_maximize->setToolTip(tx("Maximize"));
        close->setToolTip(tx("Close"));
        for (IconButton* b : {minimize, m_maximize, close}) {
            b->setAccessibleName(b->toolTip());
            b->setFocusPolicy(Qt::NoFocus);
            right->addWidget(b);
            right->addSpacing(6);
        }
        connect(minimize, &QAbstractButton::clicked, this, [this] { windowOf(this)->showMinimized(); });
        connect(m_maximize, &QAbstractButton::clicked, this, [this] {
            QWidget* w = windowOf(this);
            w->isMaximized() ? w->showNormal() : w->showMaximized();
        });
        connect(close, &QAbstractButton::clicked, this, [this] { windowOf(this)->close(); });
    }
    layout->addWidget(m_rightGroup);
}

void TitleBar::setUpdateVersion(const QString& version) {
    m_update->setVisible(!version.isEmpty());
    m_update->setToolTip(tx("Version %1 is available").arg(version));
    m_update->setAccessibleName(tx("Update to version %1").arg(version));
}

void TitleBar::setDocumentTitle(const QString& name, bool modified) {
    m_documentName = name;
    m_modified = modified;
    update();
}

void TitleBar::updateWindowState() {
    if (m_maximize) {
        m_maximize->setToolTip(windowOf(this)->isMaximized() ? tx("Restore")
                                                             : tx("Maximize"));
    }
}

void TitleBar::paintEvent(QPaintEvent* /*event*/) {
    if (!m_csd || m_documentName.isEmpty()) {
        return; // With the system title bar, the title is shown there.
    }
    QPainter p(this);
    const QFont nameFont = Theme::font(tokens::font::sizeBody, tokens::font::weightMedium);
    const QFont appFont = Theme::font(tokens::font::sizeBody);
    const QString name = m_documentName + (m_modified ? QStringLiteral(" •") : QString());
    const QString app = QStringLiteral(" — ") + QString::fromUtf8(build::kProjectName);
    const int left = m_menuBar->geometry().right() + 16;
    const int right = m_rightGroup->geometry().left() - 16;
    if (right - left < 60) {
        return;
    }
    const QFontMetrics nfm(nameFont);
    const QFontMetrics afm(appFont);
    const int appW = afm.horizontalAdvance(app);
    QString shownName = nfm.elidedText(name, Qt::ElideMiddle, std::max(0, right - left - appW));
    const int total = nfm.horizontalAdvance(shownName) + appW;
    // Centered in the window if there is room, otherwise centered in the free area.
    int x = (width() - total) / 2;
    if (x < left || x + total > right) {
        x = left + (right - left - total) / 2;
    }
    p.setFont(nameFont);
    p.setPen(themed(&ThemeColors::textPrimary));
    p.drawText(QRect(x, 0, total, height()), Qt::AlignVCenter | Qt::AlignLeft, shownName);
    p.setFont(appFont);
    p.setPen(themed(&ThemeColors::textSecondary));
    p.drawText(QRect(x + nfm.horizontalAdvance(shownName), 0, appW + 2, height()), Qt::AlignVCenter | Qt::AlignLeft,
               app);
}

void TitleBar::mousePressEvent(QMouseEvent* event) {
    if (m_csd && event->button() == Qt::LeftButton) {
        if (QWindow* handle = windowOf(this)->windowHandle()) {
            handle->startSystemMove();
            event->accept();
            return;
        }
    }
    QWidget::mousePressEvent(event);
}

void TitleBar::mouseDoubleClickEvent(QMouseEvent* event) {
    if (m_csd && event->button() == Qt::LeftButton) {
        QWidget* w = windowOf(this);
        w->isMaximized() ? w->showNormal() : w->showMaximized();
        event->accept();
        return;
    }
    QWidget::mouseDoubleClickEvent(event);
}

// --- CommandBar -------------------------------------------------------------------------------

CommandBar::CommandBar(ActionCatalog& actions, QWidget* parent) : QWidget(parent) {
    setFixedHeight(m::toolbarHeight);
    auto* layout = new QHBoxLayout(this);
    layout->setContentsMargins(10, 4, 10, 4);
    layout->setSpacing(2);
    const std::vector<std::vector<const char*>> groups = {
        {"FILE-01", "FILE-02", "FILE-05"}, {"EDIT-03", "EDIT-04", "EDIT-07"}, {"IMG-01", "EDIT-12"},
        {"EDIT-01", "EDIT-02"},            {"VIEW-06", "VIEW-07"},
    };
    for (std::size_t g = 0; g < groups.size(); ++g) {
        for (const char* id : groups[g]) {
            const QString sid = QString::fromLatin1(id);
            const auto spec = std::ranges::find_if(ActionCatalog::actionSpecs(),
                                                   [&](const ActionSpec& s) { return s.id == sid; });
            auto* b = new IconButton(spec->icon, IconButton::Variant::Ghost, this);
            b->setObjectName(sid);
            b->setAction(actions.action(sid));
            layout->addWidget(b);
        }
        if (g + 1 < groups.size()) {
            layout->addWidget(new Divider(this));
        }
    }
    // Buttons of plugins: a group of their own at the end.
    bool divided = false;
    for (const ActionCatalog::ExtraAction& extra : actions.extraActions()) {
        if (!extra.commandBar) {
            continue;
        }
        if (!divided) {
            layout->addWidget(new Divider(this));
            divided = true;
        }
        auto* b = new IconButton(extra.spec.icon, IconButton::Variant::Ghost, this);
        b->setObjectName(extra.spec.id);
        b->setAction(actions.action(extra.spec.id));
        layout->addWidget(b);
    }
    layout->addStretch(1);
}

// --- OptionsBar -------------------------------------------------------------------------------

OptionsBar::OptionsBar(QWidget* parent) : QWidget(parent), m_toolChip(new Chip(this)), m_options(new QHBoxLayout) {
    setFixedHeight(m::toolOptionsHeight - 4);
    auto* layout = new QHBoxLayout(this);
    layout->setContentsMargins(6, 0, 8, 0);
    layout->setSpacing(6);
    m_toolChip->setAccent(true);
    m_toolChip->setObjectName(QStringLiteral("toolChip"));
    m_toolChip->setToolTip(tx("Choose tool"));
    layout->addWidget(m_toolChip, 0, Qt::AlignVCenter);
    m_chipDivider = new Divider(this);
    layout->addWidget(m_chipDivider, 0, Qt::AlignVCenter);
    m_options->setSpacing(6);
    layout->addLayout(m_options);
    layout->addStretch(1);

    connect(m_toolChip, &QAbstractButton::clicked, this, [this] {
        QMenu menu(this);
        for (const tools::ToolInfo& info : tools::toolCatalog()) {
            const QString id = QString::fromStdString(info.id);
            QAction* a = menu.addAction(lineIcon(QString::fromStdString(info.iconName)),
                                        tx(info.name, "tool"));
            a->setShortcut(QKeySequence(QString(QChar::fromLatin1(info.shortcutKey))));
            a->setEnabled(std::ranges::any_of(m_tools, [&](const tools::ToolInfo& t) { return t.id == info.id; }));
            connect(a, &QAction::triggered, this, [this, id] { emit toolRequested(id); });
        }
        menu.exec(m_toolChip->mapToGlobal(QPoint(0, m_toolChip->height() + 4)));
    });
}

void OptionsBar::setAvailableTools(const std::vector<tools::ToolInfo>& tools) { m_tools = tools; }

void OptionsBar::setTool(const tools::ToolInfo& info) {
    m_toolChip->setIconName(QString::fromStdString(info.iconName));
    // Short name as in the design: first word ("Paint Bucket" → "Paint").
    const QString name = tx(info.name, "tool");
    m_toolChip->setValue(name.section(u' ', 0, 0));
    m_toolChip->setAccessibleName(tx("Tool: ") + name);

    while (QLayoutItem* item = m_options->takeAt(0)) {
        if (QWidget* w = item->widget()) {
            w->deleteLater();
        }
        delete item;
    }
    if (!m_settings) {
        return;
    }
    bool first = true;
    for (tools::ToolOption option : info.options) {
        // Antialiasing and blend mode sit set apart at the end, as in the design.
        if (!first && (option == tools::ToolOption::Antialias ||
                       (option == tools::ToolOption::Blend &&
                        std::ranges::find(info.options, tools::ToolOption::Antialias) == info.options.end()))) {
            m_options->addWidget(new Divider(this), 0, Qt::AlignVCenter);
        }
        addOption(option);
        first = false;
    }
}

void OptionsBar::showOptionsOnly(const std::vector<tools::ToolOption>& options) {
    m_embedded = true;
    m_toolChip->hide();
    m_chipDivider->hide();
    layout()->setContentsMargins(0, 0, 0, 0);
    tools::ToolInfo info;
    info.options = options;
    setTool(info);
    // Separators at the start or end of a row look lost on their own
    for (int i = m_options->count() - 1; i >= 0; --i) {
        QWidget* w = m_options->itemAt(i)->widget();
        const bool edge = i == 0 || i == m_options->count() - 1;
        if (w && edge && qobject_cast<Divider*>(w)) {
            m_options->removeWidget(w);
            w->deleteLater();
        }
    }
}

void OptionsBar::addChoice(const QString& label, const QString& icon, const QStringList& values, int current,
                           std::function<void(int)> apply) {
    auto* chip = new Chip(this);
    chip->setLabel(label);
    chip->setIconName(icon);
    chip->setValue(values.value(current));
    chip->setToolTip(label.isEmpty() ? values.value(current) : label);
    chip->setProperty("choice", current);
    m_options->addWidget(chip, 0, Qt::AlignVCenter);
    connect(chip, &QAbstractButton::clicked, this, [this, chip, values, apply] {
        QMenu menu(this);
        for (int i = 0; i < values.size(); ++i) {
            QAction* a = menu.addAction(values[i]);
            a->setCheckable(true);
            a->setChecked(i == chip->property("choice").toInt());
            connect(a, &QAction::triggered, this, [this, chip, values, apply, i] {
                chip->setValue(values[i]);
                chip->setProperty("choice", i);
                apply(i);
                emit settingsChanged();
            });
        }
        menu.exec(chip->mapToGlobal(QPoint(0, chip->height() + 4)));
    });
}

QIcon OptionsBar::shapeIcon(core::ShapeKind kind, int size) const {
    const qreal dpr = devicePixelRatioF();
    QPixmap pm(QSize(size, size) * dpr);
    pm.setDevicePixelRatio(dpr);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing);
    QPainterPath path;
    path.setFillRule(Qt::WindingFill);
    for (const auto& poly : core::shapeOutline(kind, {2, 2}, {size - 2.0, size - 2.0})) {
        QPolygonF q;
        for (const core::PointF& pt : poly) {
            q << QPointF(pt.x, pt.y);
        }
        path.addPolygon(q);
        path.closeSubpath();
    }
    QColor fill = themed(&ThemeColors::accent);
    fill.setAlphaF(0.35);
    p.setBrush(fill);
    p.setPen(QPen(themed(&ThemeColors::accent), 1.2));
    p.drawPath(path);
    return QIcon(pm);
}

void OptionsBar::addOption(tools::ToolOption option) {
    tools::ToolSettings& s = *m_settings;
    switch (option) {
    case tools::ToolOption::SelectionMode: {
        static const core::SelectionMode modes[] = {core::SelectionMode::Replace, core::SelectionMode::Union,
                                                     core::SelectionMode::Exclude, core::SelectionMode::Intersect,
                                                     core::SelectionMode::Xor};
        int current = 0;
        for (int i = 0; i < 5; ++i) {
            current = modes[i] == s.selectionMode ? i : current;
        }
        addChoice(tx("Selection mode"), QString(),
                  {tx("Replace"), tx("Union (Ctrl)"),
                   tx("Exclude (right click)"), tx("Intersect (Alt)"),
                   tx("Invert (Ctrl + right click)")},
                  current, [this](int i) { m_settings->selectionMode = modes[i]; });
        break;
    }
    case tools::ToolOption::BrushWidth: {
        auto* spin = new OptionSpin(tx("Size"), 1, 2000, tx(" px"), this);
        spin->setPresets({1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 12, 15, 20, 25, 30, 40, 50, 60, 70, 80, 90, 100, 125, 150,
                          175, 200, 250, 300, 400, 500, 750, 1000});
        spin->setValue(s.brushWidth);
        spin->setObjectName(QStringLiteral("optionBrushWidth"));
        connect(spin, &OptionSpin::valueChanged, this, [this](int v) {
            m_settings->brushWidth = v;
            emit settingsChanged();
        });
        m_options->addWidget(spin, 0, Qt::AlignVCenter);
        break;
    }
    case tools::ToolOption::Hardness:
    case tools::ToolOption::Tolerance: {
        const bool hardness = option == tools::ToolOption::Hardness;
        auto* slider = new OptionSlider(hardness ? tx("Hardness") : tx("Tolerance"), 0, 100,
                                        QStringLiteral(" %"), this);
        slider->setValue(hardness ? s.hardness : s.tolerance);
        slider->setObjectName(hardness ? QStringLiteral("optionHardness") : QStringLiteral("optionTolerance"));
        connect(slider, &OptionSlider::valueChanged, this, [this, hardness](int v) {
            (hardness ? m_settings->hardness : m_settings->tolerance) = v;
            emit settingsChanged();
        });
        m_options->addWidget(slider, 0, Qt::AlignVCenter);
        break;
    }
    case tools::ToolOption::Spacing: {
        // As in the original 1–100 % ⚠︎ limits not re-measured
        auto* slider = new OptionSlider(tx("Spacing"), 1, 100, QStringLiteral(" %"), this);
        slider->setValue(s.brushSpacing);
        slider->setObjectName(QStringLiteral("optionSpacing"));
        connect(slider, &OptionSlider::valueChanged, this, [this](int v) {
            m_settings->brushSpacing = v;
            emit settingsChanged();
        });
        m_options->addWidget(slider, 0, Qt::AlignVCenter);
        break;
    }
    case tools::ToolOption::Antialias:
        addChoice(QString(), QStringLiteral("antialias"), {tx("Antialiasing"), tx("Antialiasing off")},
                  s.antialias ? 0 : 1, [this](int i) { m_settings->antialias = i == 0; });
        break;
    case tools::ToolOption::Blend: {
        // Blend mode: all 14 blend modes + "Overwrite"; wording as in the tool menu of the original 5.2
        static const QStringList names = {
            tx("Normal"),         tx("Multiply"),      tx("Additive"),
            tx("Color Burn"), tx("Color Dodge"), tx("Reflect"),
            tx("Glow"),       tx("Overlay"),        tx("Difference"),
            tx("Negation"),      tx("Lighten"),           tx("Darken"),
            tx("Screen"), tx("XOR"),         tx("Overwrite")};
        const int overwrite = int(names.size()) - 1;
        addChoice(QString(), QStringLiteral("blend"), names,
                  s.blend == core::PaintBlend::Overwrite ? overwrite : int(s.blendMode), [this, overwrite](int i) {
                      m_settings->blend = i == overwrite ? core::PaintBlend::Overwrite : core::PaintBlend::Normal;
                      m_settings->blendMode = i == overwrite ? core::BlendMode::Normal : core::BlendMode(i);
                  });
        break;
    }
    case tools::ToolOption::FloodMode:
        addChoice(tx("Flood mode"), QString(), {tx("Contiguous"), tx("Global")},
                  s.floodMode == core::FloodMode::Global ? 1 : 0, [this](int i) {
                      m_settings->floodMode = i == 1 ? core::FloodMode::Global : core::FloodMode::Contiguous;
                  });
        break;
    case tools::ToolOption::Sampling:
        addChoice(tx("Sampling"), QString(), {tx("Layer"), tx("Image")},
                  s.sampling == tools::SampleSource::Image ? 1 : 0, [this](int i) {
                      m_settings->sampling = i == 1 ? tools::SampleSource::Image : tools::SampleSource::Layer;
                  });
        break;
    case tools::ToolOption::PickerSize: {
        // Sampling sizes as in the original 5.2
        static const QList<int> sizes = {1, 3, 5, 11, 31, 51};
        QStringList labels;
        for (int n : sizes) {
            labels << (n == 1 ? tx("Single Pixel") : tx("%1 × %1 Pixels").arg(n));
        }
        addChoice(tx("Sampling size"), QString(), labels, std::max(0, int(sizes.indexOf(s.pickerSize))),
                  [this](int i) { m_settings->pickerSize = sizes.value(i, 1); });
        break;
    }
    case tools::ToolOption::Interpolation: {
        static const core::Interpolation modes[] = {core::Interpolation::Bicubic, core::Interpolation::Bilinear,
                                                     core::Interpolation::NearestNeighbor};
        int current = 0;
        for (int i = 0; i < 3; ++i) {
            current = modes[i] == s.interpolation ? i : current;
        }
        addChoice(tx("Interpolation"), QString(),
                  {tx("Bicubic"), tx("Bilinear"), tx("Nearest Neighbor")}, current,
                  [this](int i) { m_settings->interpolation = modes[i]; });
        break;
    }
    case tools::ToolOption::GradientType: {
        // Order and names as in the original 5.2
        static const std::pair<const char*, const char*> types[] = {
            {"gradLinear", "Linear"},       {"gradReflected", "Linear (Reflected)"}, {"gradDiamond", "Diamond"},
            {"gradRadial", "Radial"},       {"gradConical", "Conical"},
            {"gradSpiral", "Spiral (Clockwise)"}, {"gradSpiralCCW", "Spiral (Counter-Clockwise)"}};
        auto* group = new SegmentGroup(this);
        group->setObjectName(QStringLiteral("optionGradientType"));
        auto* buttons = new QButtonGroup(group);
        buttons->setExclusive(true);
        for (int i = 0; i < core::kGradientTypeCount; ++i) {
            IconButton* b = group->addButton(QString::fromLatin1(types[i].first));
            b->setCheckable(true);
            b->setChecked(int(s.gradientType) == i);
            b->setToolTip(tx(types[i].second));
            b->setAccessibleName(tx(types[i].second));
            buttons->addButton(b, i);
        }
        connect(buttons, &QButtonGroup::idClicked, this, [this](int id) {
            m_settings->gradientType = core::GradientType(id);
            emit settingsChanged();
        });
        m_options->addWidget(group, 0, Qt::AlignVCenter);
        m_options->addWidget(new Divider(this), 0, Qt::AlignVCenter);
        break;
    }
    case tools::ToolOption::FillPattern: {
        // OPT-04 fill: solid color and the original's 53 hatch patterns, each with a preview
        auto* chip = new Chip(this);
        chip->setObjectName(QStringLiteral("optionFill"));
        chip->setLabel(tx("Fill"));
        chip->setValue(tx(core::hatchName(s.fillHatch)));
        chip->setToolTip(tx("Fill"));
        m_options->addWidget(chip, 0, Qt::AlignVCenter);
        connect(chip, &QAbstractButton::clicked, this, [this, chip] {
            QMenu menu(this);
            const QColor ink = themed(&ThemeColors::textPrimary);
            for (int h = 0; h <= core::kHatchCount; ++h) {
                QImage icon(16, 16, QImage::Format_ARGB32);
                for (int y = 0; y < 16; ++y) {
                    for (int x = 0; x < 16; ++x) {
                        QColor c = ink;
                        c.setAlpha(h == 0 ? 255 : core::hatchCoverage(h, x, y));
                        icon.setPixelColor(x, y, c);
                    }
                }
                QAction* a = menu.addAction(QIcon(QPixmap::fromImage(icon)), tx(core::hatchName(h)));
                a->setCheckable(true);
                a->setChecked(h == m_settings->fillHatch);
                connect(a, &QAction::triggered, this, [this, chip, h] {
                    m_settings->fillHatch = h;
                    chip->setValue(tx(core::hatchName(h)));
                    emit settingsChanged();
                });
            }
            menu.exec(chip->mapToGlobal(QPoint(0, chip->height() + 4)));
        });
        break;
    }
    case tools::ToolOption::SelectionSize: {
        // As in the original 5.2: Any Size / Fixed Ratio / Fixed Size, plus width ⇄ height
        auto* width = new OptionSpin(tx("Width"), 1, 65535, QString(), this);
        auto* height = new OptionSpin(tx("Height"), 1, 65535, QString(), this);
        auto* swap = new IconButton(QStringLiteral("swap"), IconButton::Variant::Ghost, this);
        swap->setToolTip(tx("Swap width and height"));
        width->setObjectName(QStringLiteral("optionSelectionWidth"));
        height->setObjectName(QStringLiteral("optionSelectionHeight"));
        swap->setObjectName(QStringLiteral("optionSelectionSwap"));
        width->setValue(s.selectionWidth);
        height->setValue(s.selectionHeight);
        const auto showFields = [width, height, swap](bool on) {
            width->setVisible(on);
            height->setVisible(on);
            swap->setVisible(on);
        };
        addChoice(QString(), QString(), {tx("Any Size"), tx("Fixed Ratio"), tx("Fixed Size")},
                  int(s.selectionSize), [this, showFields](int i) {
                      m_settings->selectionSize = tools::SelectionSize(i);
                      showFields(i != 0);
                  });
        m_options->itemAt(m_options->count() - 1)->widget()->setObjectName(QStringLiteral("optionSelectionSize"));
        m_options->addWidget(width, 0, Qt::AlignVCenter);
        m_options->addWidget(swap, 0, Qt::AlignVCenter);
        m_options->addWidget(height, 0, Qt::AlignVCenter);
        showFields(s.selectionSize != tools::SelectionSize::Any);
        connect(width, &OptionSpin::valueChanged, this, [this](int v) {
            m_settings->selectionWidth = v;
            emit settingsChanged();
        });
        connect(height, &OptionSpin::valueChanged, this, [this](int v) {
            m_settings->selectionHeight = v;
            emit settingsChanged();
        });
        connect(swap, &QAbstractButton::clicked, this, [width, height] {
            const int w = width->value();
            width->setValue(height->value());
            height->setValue(w);
        });
        break;
    }
    case tools::ToolOption::GammaMode:
        addChoice(tx("Gamma Mode"), QString(), {tx("Gamma Corrected"), tx("Ignore Gamma")},
                  s.moveGammaCorrect ? 0 : 1, [this](int i) { m_settings->moveGammaCorrect = i == 0; });
        break;
    case tools::ToolOption::Pressure:
        // ⚠︎ Wording: the original only shows icons (pen with/without cross)
        addChoice(tx("Pen pressure"), QString(), {tx("On"), tx("Off")},
                  s.pressure ? 0 : 1, [this](int i) { m_settings->pressure = i == 0; });
        break;
    case tools::ToolOption::PickerAfter:
        addChoice(tx("After Click"), QString(),
                  {tx("Do not switch tool"), tx("Switch to previous tool"), tx("Switch to Pencil tool")},
                  int(s.pickerAfter), [this](int i) { m_settings->pickerAfter = tools::PickerAfter(i); });
        break;
    case tools::ToolOption::ToleranceAlphaMode:
        addChoice(QString(), QString(), {tx("Premultiplied"), tx("Straight", "alpha")},
                  s.tolerancePremultiplied ? 0 : 1,
                  [this](int i) { m_settings->tolerancePremultiplied = i == 0; });
        break;
    case tools::ToolOption::RecolorSampling:
        addChoice(tx("Sampling", "color picker"), QString(), {tx("Once"), tx("Secondary Color")},
                  s.recolorSampleSecondary ? 1 : 0,
                  [this](int i) { m_settings->recolorSampleSecondary = i == 1; });
        break;
    case tools::ToolOption::Font: {
        auto* fonts = new QFontComboBox(this);
        fonts->setObjectName(QStringLiteral("optionFont"));
        fonts->setToolTip(tx("Font"));
        fonts->setAccessibleName(tx("Font"));
        fonts->setFixedWidth(180);
        fonts->setCurrentFont(QFont(QString::fromStdString(s.text.family)));
        // Write back the chosen family (fallback font if the stored one is missing)
        m_settings->text.family = fonts->currentFont().family().toStdString();
        connect(fonts, &QFontComboBox::currentFontChanged, this, [this](const QFont& f) {
            m_settings->text.family = f.family().toStdString();
            emit settingsChanged();
        });
        // Allow typing on right after the selection
        connect(fonts, qOverload<int>(&QComboBox::activated), this, [this] { emit focusCanvasRequested(); });
        m_options->addWidget(fonts, 0, Qt::AlignVCenter);
        break;
    }
    case tools::ToolOption::FontSize: {
        auto* spin = new OptionSpin(tx("Size"), 1, 2000, tx(" pt"), this);
        spin->setPresets({8, 9, 10, 11, 12, 14, 16, 18, 20, 22, 24, 26, 28, 36, 48, 72, 84, 96, 108, 144, 192, 216, 288});
        spin->setValue(int(s.text.pointSize));
        spin->setObjectName(QStringLiteral("optionFontSize"));
        connect(spin, &OptionSpin::valueChanged, this, [this](int v) {
            m_settings->text.pointSize = v;
            emit settingsChanged();
        });
        m_options->addWidget(spin, 0, Qt::AlignVCenter);
        addChoice(tx("Metric"), QString(),
                  {tx("Points (image DPI)"), tx("Fixed (96 DPI)")}, s.text.fixed96 ? 1 : 0,
                  [this](int i) { m_settings->text.fixed96 = i == 1; });
        break;
    }
    case tools::ToolOption::FontStyle: {
        static const std::pair<const char*, const char*> styles[] = {
            {"bold", "Bold"}, {"italic", "Italic"}, {"underline", "Underline"}, {"strikeout", "Strikeout"}};
        m_options->addWidget(new Divider(this), 0, Qt::AlignVCenter);
        auto* group = new SegmentGroup(this);
        group->setObjectName(QStringLiteral("optionFontStyle"));
        bool* flags[] = {&m_settings->text.bold, &m_settings->text.italic, &m_settings->text.underline,
                         &m_settings->text.strikeout};
        for (int i = 0; i < 4; ++i) {
            IconButton* b = group->addButton(QString::fromLatin1(styles[i].first));
            b->setCheckable(true);
            b->setChecked(*flags[i]);
            b->setToolTip(tx(styles[i].second));
            b->setAccessibleName(tx(styles[i].second));
            bool* flag = flags[i];
            connect(b, &QAbstractButton::toggled, this, [this, flag](bool on) {
                *flag = on;
                emit settingsChanged();
            });
        }
        m_options->addWidget(group, 0, Qt::AlignVCenter);
        break;
    }
    case tools::ToolOption::TextRenderMode:
        addChoice(QString(), QString(),
                  {tx("Smooth"), tx("Sharp (Modern)"), tx("Sharp (Classic)")},
                  int(s.text.renderMode),
                  [this](int i) { m_settings->text.renderMode = tools::TextRenderMode(i); });
        break;
    case tools::ToolOption::TextAlign: {
        static const std::pair<const char*, const char*> aligns[] = {
            {"alignLeft", "Left align"}, {"alignCenter", "Centered"}, {"alignRight", "Right align"}};
        auto* group = new SegmentGroup(this);
        group->setObjectName(QStringLiteral("optionTextAlign"));
        auto* buttons = new QButtonGroup(group);
        for (int i = 0; i < 3; ++i) {
            IconButton* b = group->addButton(QString::fromLatin1(aligns[i].first));
            b->setCheckable(true);
            b->setChecked(int(s.text.align) == i);
            b->setToolTip(tx(aligns[i].second));
            b->setAccessibleName(tx(aligns[i].second));
            buttons->addButton(b, i);
        }
        connect(buttons, &QButtonGroup::idClicked, this, [this](int id) {
            m_settings->text.align = tools::TextAlign(id);
            emit settingsChanged();
        });
        m_options->addWidget(group, 0, Qt::AlignVCenter);
        break;
    }
    case tools::ToolOption::CurveType: {
        static const std::pair<const char*, const char*> types[] = {
            {"curveStraight", "Straight"}, {"curveSpline", "Spline (Polyline)"}, {"curveBezier", "Bézier"}};
        auto* group = new SegmentGroup(this);
        group->setObjectName(QStringLiteral("optionCurveType"));
        auto* buttons = new QButtonGroup(group);
        for (int i = 0; i < 3; ++i) {
            IconButton* b = group->addButton(QString::fromLatin1(types[i].first));
            b->setCheckable(true);
            b->setChecked(int(s.curveType) == i);
            b->setToolTip(tx(types[i].second));
            b->setAccessibleName(tx(types[i].second));
            buttons->addButton(b, i);
        }
        connect(buttons, &QButtonGroup::idClicked, this, [this](int id) {
            m_settings->curveType = core::CurveType(id);
            emit settingsChanged();
        });
        m_options->addWidget(group, 0, Qt::AlignVCenter);
        m_options->addWidget(new Divider(this), 0, Qt::AlignVCenter);
        break;
    }
    case tools::ToolOption::LineStyle: {
        static const QStringList caps = {tx("Flat"), tx("Arrow"),
                                         tx("Filled arrow"), tx("Rounded")};
        m_options->addWidget(new Divider(this), 0, Qt::AlignVCenter);
        addChoice(tx("Start"), QString(), caps, int(s.lineStartCap),
                  [this](int i) { m_settings->lineStartCap = core::LineCap(i); });
        addChoice(tx("Dash"), QString(),
                  {tx("Solid"), tx("Dashed"), tx("Dotted"),
                   tx("Dash, dot"), tx("Dash, dot, dot")},
                  int(s.lineDash), [this](int i) { m_settings->lineDash = core::DashStyle(i); });
        addChoice(tx("End"), QString(), caps, int(s.lineEndCap),
                  [this](int i) { m_settings->lineEndCap = core::LineCap(i); });
        break;
    }
    case tools::ToolOption::DashStyle:
        addChoice(tx("Style"), QString(),
                  {tx("Solid"), tx("Dashed"), tx("Dotted"),
                   tx("Dash, dot"), tx("Dash, dot, dot")},
                  int(s.lineDash), [this](int i) { m_settings->lineDash = core::DashStyle(i); });
        break;
    case tools::ToolOption::ShapeDrawType:
        addChoice(QString(), QStringLiteral("shapeOutline"),
                  {tx("Draw shape outline"), tx("Draw filled shape"),
                   tx("Draw filled shape with outline")},
                  int(s.shapeDrawType), [this](int i) { m_settings->shapeDrawType = core::ShapeDrawType(i); });
        break;
    case tools::ToolOption::ShapeKind: {
        auto* chip = new Chip(this);
        chip->setObjectName(QStringLiteral("optionShapeKind"));
        chip->setIconName(QStringLiteral("shapes"));
        chip->setValue(tx(std::string(core::shapeName(s.shapeKind))));
        chip->setToolTip(tx("Shape"));
        m_options->addWidget(chip, 0, Qt::AlignVCenter);
        connect(chip, &QAbstractButton::clicked, this, [this, chip] {
            // Grid with groups as in the original instead of one long list
            QMenu menu(this);
            auto* panel = new QWidget(&menu);
            auto* layout = new QVBoxLayout(panel);
            layout->setContentsMargins(10, 8, 10, 10);
            layout->setSpacing(4);
            for (const core::ShapeGroup& group : core::shapeGroups()) {
                auto* caption = new QLabel(tx(std::string(group.name)), panel);
                caption->setProperty("role", QStringLiteral("secondary"));
                layout->addWidget(caption);
                auto* row = new QHBoxLayout;
                row->setSpacing(4);
                for (int i = 0; i < group.count; ++i) {
                    const auto kind = core::ShapeKind(int(group.first) + i);
                    const auto name = core::shapeName(kind);
                    const QString label = tx(std::string(name));
                    auto* button = new QToolButton(panel);
                    button->setIcon(shapeIcon(kind, 24));
                    button->setIconSize(QSize(24, 24));
                    button->setFixedSize(34, 34);
                    button->setAutoRaise(true);
                    button->setCheckable(true);
                    button->setChecked(kind == m_settings->shapeKind);
                    button->setToolTip(label);
                    button->setAccessibleName(label);
                    button->setObjectName(QStringLiteral("shape%1").arg(int(kind)));
                    connect(button, &QToolButton::clicked, &menu, [this, chip, kind, label, &menu] {
                        m_settings->shapeKind = kind;
                        chip->setValue(label);
                        menu.close();
                        emit settingsChanged();
                    });
                    row->addWidget(button);
                }
                row->addStretch(1);
                layout->addLayout(row);
            }
            auto* action = new QWidgetAction(&menu);
            action->setDefaultWidget(panel);
            menu.addAction(action);
            menu.exec(chip->mapToGlobal(QPoint(0, chip->height() + 4)));
        });
        break;
    }
    case tools::ToolOption::GradientMode:
        addChoice(QString(), s.gradientAlpha ? QStringLiteral("modeAlpha") : QStringLiteral("modeColor"),
                  {tx("Gradient"), tx("Transparency mode")}, s.gradientAlpha ? 1 : 0,
                  [this](int i) { m_settings->gradientAlpha = i == 1; });
        break;
    case tools::ToolOption::GradientRepeat:
        addChoice(QString(), QString(),
                  {tx("No repeat"), tx("Sawtooth repeat"),
                   tx("Triangle repeat")},
                  int(s.gradientRepeat), [this](int i) { m_settings->gradientRepeat = core::GradientRepeat(i); });
        break;
    case tools::ToolOption::Finish: {
        m_options->addWidget(new Divider(this), 0, Qt::AlignVCenter);
        auto* chip = new Chip(this);
        chip->setIconName(QStringLiteral("check"));
        chip->setValue(tx("Finish"));
        chip->setToolTip(tx("Finish (Enter)"));
        chip->setObjectName(QStringLiteral("optionFinish"));
        connect(chip, &QAbstractButton::clicked, this, &OptionsBar::finishRequested);
        m_options->addWidget(chip, 0, Qt::AlignVCenter);
        break;
    }
    }
}

void OptionsBar::paintEvent(QPaintEvent* /*event*/) {
    if (m_embedded || !m_paintsBackground) {
        return;
    }
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(Qt::NoPen);
    p.setBrush(themed(&ThemeColors::bgSubtle));
    p.drawRoundedRect(QRectF(rect()), 10, 10);
}

// --- ImageTab ---------------------------------------------------------------------------------

ImageTab::ImageTab(QWidget* parent) : QWidget(parent) {
    setFixedSize(sizeHint());
    setAttribute(Qt::WA_Hover);
    m_timer.setSingleShot(true);
    m_timer.setInterval(200);
    connect(&m_timer, &QTimer::timeout, this, &ImageTab::rebuildThumbnail);
}

QSize ImageTab::sizeHint() const { return {m::imageTabWidth, m::imageTabHeight}; }

void ImageTab::setDocument(const core::Document* document, const QString& name, bool modified) {
    const bool changed = document != m_document;
    m_document = document;
    m_name = name;
    m_modified = modified;
    setToolTip(name);
    setAccessibleName(name);
    if (changed) {
        rebuildThumbnail();
    }
    update();
}

void ImageTab::scheduleThumbnailUpdate() { m_timer.start(); }

QImage documentThumbnail(const core::Document& document, QSize box) {
    const core::Size size = document.size();
    const QSize target = QSize(size.width, size.height).scaled(box, Qt::KeepAspectRatio).expandedTo(QSize(1, 1));
    // Point sampling of the flattened image: cheap enough for thumbnails.
    QImage img(target, QImage::Format_ARGB32);
    std::vector<core::ColorBgra> row(static_cast<std::size_t>(size.width));
    for (int y = 0; y < target.height(); ++y) {
        const int sy = std::min(size.height - 1, int((y + 0.5) * size.height / target.height()));
        core::compositeRect(document, core::Rect{0, sy, size.width, 1}, row.data(), size.width);
        auto* line = reinterpret_cast<core::ColorBgra*>(img.scanLine(y));
        for (int x = 0; x < target.width(); ++x) {
            const int sx = std::min(size.width - 1, int((x + 0.5) * size.width / target.width()));
            line[x] = row[static_cast<std::size_t>(sx)];
        }
    }
    return img;
}

void ImageTab::rebuildThumbnail() {
    m_thumbnail = m_document ? documentThumbnail(*m_document, QSize(112, 76)) : QImage();
    update();
}

void ImageTab::setSelected(bool selected) {
    if (m_selected != selected) {
        m_selected = selected;
        update();
    }
}

void ImageTab::paintEvent(QPaintEvent* /*event*/) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QRectF r = QRectF(rect()).adjusted(0.75, 0.75, -0.75, -0.75);
    if (m_selected) {
        p.setPen(QPen(themed(&ThemeColors::accent), 1.5));
        p.setBrush(themed(&ThemeColors::bgSelected));
    } else {
        p.setPen(QPen(themed(&ThemeColors::borderSubtle), 1));
        p.setBrush(themed(underMouse() ? &ThemeColors::bgControlHover : &ThemeColors::bgControl));
    }
    p.drawRoundedRect(r, 10, 10);

    // Compact: preview on the left, name on the right, close at the right edge
    const QRectF thumbArea(6, 6, 44, height() - 12);
    QPainterPath clip;
    clip.addRoundedRect(thumbArea, 6, 6);
    p.save();
    p.setClipPath(clip);
    p.fillRect(thumbArea, themed(&ThemeColors::checkerA));
    for (int y = 0; y < thumbArea.height(); y += 4) {
        for (int x = (y / 4) % 2 * 4; x < thumbArea.width(); x += 8) {
            p.fillRect(QRectF(thumbArea.left() + x, thumbArea.top() + y, 4, 4), themed(&ThemeColors::checkerB));
        }
    }
    if (!m_thumbnail.isNull()) {
        // As in the design: the preview fills the area (cropped instead of bordered).
        const QSizeF s = QSizeF(m_thumbnail.size()).scaled(thumbArea.size(), Qt::KeepAspectRatioByExpanding);
        p.drawImage(QRectF(thumbArea.center() - QPointF(s.width(), s.height()) / 2, s), m_thumbnail);
    }
    p.restore();
    p.setPen(QPen(themed(&ThemeColors::borderSubtle), 1));
    p.setBrush(Qt::NoBrush);
    p.drawRoundedRect(thumbArea, 6, 6);

    p.setFont(Theme::font(tokens::font::sizeSmall, tokens::font::weightMedium));
    p.setPen(themed(&ThemeColors::textPrimary));
    const QRectF text(thumbArea.right() + 8, 0, closeCenter().x() - 9 - thumbArea.right() - 8, height());
    const QString title = p.fontMetrics().elidedText(m_name + (m_modified ? QStringLiteral(" •") : QString()),
                                                     Qt::ElideMiddle, int(text.width()));
    p.drawText(text, Qt::AlignVCenter | Qt::AlignLeft, title);

    // Close button on the right, highlighted under the mouse
    const QPointF c = closeCenter();
    if (underMouse()) {
        p.setPen(Qt::NoPen);
        p.setBrush(themed(&ThemeColors::bgControlHover));
        p.drawEllipse(c, 9, 9);
    }
    paintIcon(p, QStringLiteral("close"), QRectF(c.x() - 5, c.y() - 5, 10, 10), themed(&ThemeColors::textSecondary));
}

void ImageTab::mousePressEvent(QMouseEvent* event) {
    if (event->button() == Qt::LeftButton && QLineF(event->position(), closeCenter()).length() <= 10) {
        emit closeRequested();
        return;
    }
    if (event->button() == Qt::MiddleButton) {
        emit closeRequested();
        return;
    }
    if (event->button() == Qt::LeftButton) {
        emit clicked();
        return;
    }
    QWidget::mousePressEvent(event);
}

// --- ImageTabBar ------------------------------------------------------------------------------

ImageTabBar::ImageTabBar(QWidget* parent)
    : QWidget(parent), m_scroll(new QScrollArea(this)), m_strip(new QWidget), m_row(new QHBoxLayout(m_strip)),
      m_left(new IconButton(QStringLiteral("chevronDown"), IconButton::Variant::Ghost, this)),
      m_right(new IconButton(QStringLiteral("chevronDown"), IconButton::Variant::Ghost, this)) {
    auto* layout = new QHBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(2);
    m_row->setContentsMargins(0, 0, 0, 0);
    m_row->setSpacing(6);
    m_row->addStretch();
    m_strip->setAutoFillBackground(false);
    m_scroll->setWidget(m_strip);
    m_scroll->setWidgetResizable(true);
    m_scroll->setFrameShape(QFrame::NoFrame);
    m_scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_scroll->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_scroll->viewport()->setAutoFillBackground(false);
    m_scroll->setStyleSheet(QStringLiteral("QScrollArea { background: transparent; }"));
    m_scroll->setFixedHeight(m::imageTabHeight);
    for (IconButton* b : {m_left, m_right}) {
        b->setButtonSize(22);
        b->setIconSize(14);
    }
    m_left->setIconName(QStringLiteral("chevronLeft"));
    m_right->setIconName(QStringLiteral("chevronRight"));
    m_left->setToolTip(tx("Previous images"));
    m_right->setToolTip(tx("More images"));
    layout->addWidget(m_left, 0, Qt::AlignVCenter);
    layout->addWidget(m_scroll, 1);
    layout->addWidget(m_right, 0, Qt::AlignVCenter);
    connect(m_left, &QAbstractButton::clicked, this, [this] {
        m_scroll->horizontalScrollBar()->setValue(m_scroll->horizontalScrollBar()->value() - m::imageTabWidth - 6);
        m_scrollTarget = m_scroll->horizontalScrollBar()->value();
        updateArrows();
    });
    connect(m_right, &QAbstractButton::clicked, this, [this] {
        m_scroll->horizontalScrollBar()->setValue(m_scroll->horizontalScrollBar()->value() + m::imageTabWidth + 6);
        m_scrollTarget = m_scroll->horizontalScrollBar()->value();
        updateArrows();
    });
    connect(m_scroll->horizontalScrollBar(), &QScrollBar::rangeChanged, this, [this](int, int max) {
        if (m_scrollTarget >= 0) {
            m_scroll->horizontalScrollBar()->setValue(std::min(m_scrollTarget, max));
        }
        updateArrows();
    });
    // Own minimum width, otherwise the layout would adopt the fixed width of the scroll area and the
    // bar could not shrink in a narrow window
    setMinimumWidth(minimumSizeHint().width());
    updateArrows();
}

int ImageTabBar::addTab(const core::Document* document, const QString& name, bool modified) {
    auto* tab = new ImageTab(m_strip);
    tab->setDocument(document, name, modified);
    tab->setSelected(false);
    m_row->insertWidget(m_row->count() - 1, tab);
    m_tabs.append(tab);
    connect(tab, &ImageTab::clicked, this, [this, tab] {
        const int i = int(m_tabs.indexOf(tab));
        if (i != m_current) {
            emit currentChanged(i);
        }
    });
    connect(tab, &ImageTab::closeRequested, this, [this, tab] { emit closeRequested(int(m_tabs.indexOf(tab))); });
    freeze();
    updateWidth();
    return count() - 1;
}

/// While tabs are added or removed, width, position and scrolling change in several steps.
/// Do not show intermediate states (the bar would flicker): repaint only once everything is in place.
void ImageTabBar::freeze() {
    if (m_frozen) {
        return;
    }
    m_frozen = true;
    setUpdatesEnabled(false);
    QTimer::singleShot(0, this, [this] {
        if (QWidget* top = window(); top && top->layout()) {
            top->layout()->activate(); // header row distributes the new width
        }
        m_row->activate();
        fitToWidth();
        ensureVisible(m_current);
        m_frozen = false;
        setUpdatesEnabled(true);
        update();
    });
}

void ImageTabBar::removeTab(int index) {
    if (index < 0 || index >= count()) {
        return;
    }
    freeze();
    ImageTab* tab = m_tabs.takeAt(index);
    tab->deleteLater();
    if (m_current == index) {
        m_current = -1;
    } else if (m_current > index) {
        --m_current;
    }
    updateWidth();
}

QSize ImageTabBar::sizeHint() const {
    const int visible = std::max(1, count());
    const int arrows = count() > 1 ? 2 * (22 + 2) : 0;
    return {visible * m::imageTabWidth + (visible - 1) * 6 + arrows, m::imageTabHeight};
}

QSize ImageTabBar::minimumSizeHint() const { return {m::imageTabWidth + 2 * (22 + 2), m::imageTabHeight}; }

/// All tabs side by side as far as the free width allows; otherwise the bar scrolls.
void ImageTabBar::updateWidth() {
    updateGeometry(); // report the new preferred width
    fitToWidth();     // and fit to the current width right away
}

void ImageTabBar::setCurrentIndex(int index) {
    m_current = index;
    for (int i = 0; i < count(); ++i) {
        m_tabs[i]->setSelected(i == index);
    }
    ensureVisible(index);
}

void ImageTabBar::updateTab(int index, const QString& name, bool modified) {
    if (ImageTab* t = tab(index)) {
        t->setDocument(t->document(), name, modified);
    }
}

void ImageTabBar::ensureVisible(int index) {
    // Compute in whole tab steps instead of widget positions: those are not set yet right after
    // adding or resizing. Reapply on every range change.
    if (index < 0 || index >= count()) {
        return;
    }
    QScrollBar* bar = m_scroll->horizontalScrollBar();
    const int step = m::imageTabWidth + 6;
    const int visible = std::max(1, (m_scroll->maximumWidth() + 6) / step);
    int first = (bar->value() + step / 2) / step;
    first = std::clamp(first, std::max(0, index - visible + 1), index);
    first = std::clamp(first, 0, std::max(0, count() - visible));
    m_scrollTarget = first * step;
    bar->setValue(std::min(m_scrollTarget, bar->maximum()));
    updateArrows();
}

void ImageTabBar::resizeEvent(QResizeEvent* event) {
    QWidget::resizeEvent(event);
    fitToWidth();
}

/// Show whole tabs only: trim the visible area to a multiple of the tab width.
void ImageTabBar::fitToWidth() {
    const int arrows = count() > 1 ? 2 * (22 + 2) : 0;
    const int fit = std::max(1, (width() - arrows + 6) / (m::imageTabWidth + 6));
    const int visible = std::max(1, std::min(count(), fit));
    m_scroll->setFixedWidth(visible * m::imageTabWidth + (visible - 1) * 6);
    ensureVisible(m_current);
    updateArrows();
}

void ImageTabBar::updateArrows() {
    const QScrollBar* bar = m_scroll->horizontalScrollBar();
    const bool overflow = bar->maximum() > 0;
    m_left->setVisible(overflow);
    m_right->setVisible(overflow);
    m_left->setEnabled(bar->value() > 0);
    m_right->setEnabled(bar->value() < bar->maximum());
}

// --- OverflowStrip ----------------------------------------------------------------------------

OverflowStrip::OverflowStrip(QWidget* content, QWidget* parent)
    : QWidget(parent), m_content(content), m_scroll(new QScrollArea(this)),
      m_left(new IconButton(QStringLiteral("chevronLeft"), IconButton::Variant::Ghost, this)),
      m_right(new IconButton(QStringLiteral("chevronRight"), IconButton::Variant::Ghost, this)) {
    setObjectName(QStringLiteral("overflowStrip"));
    setFixedHeight(content->height() > 0 ? content->height() : content->sizeHint().height());
    auto* layout = new QHBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    m_scroll->setWidget(content);
    m_scroll->setWidgetResizable(true);
    m_scroll->setFrameShape(QFrame::NoFrame);
    m_scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_scroll->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_scroll->viewport()->setAutoFillBackground(false);
    m_scroll->setStyleSheet(QStringLiteral("QScrollArea { background: transparent; }"));
    m_scroll->viewport()->installEventFilter(this);
    content->installEventFilter(this);
    for (IconButton* b : {m_left, m_right}) {
        b->setButtonSize(28);
        b->setIconSize(14);
        b->setAttribute(Qt::WA_Hover);
        b->setFocusPolicy(Qt::NoFocus); // Enter/Space belong to the canvas or the options
        b->installEventFilter(this);
    }
    m_left->setObjectName(QStringLiteral("overflowLeft"));
    m_right->setObjectName(QStringLiteral("overflowRight"));
    m_left->setToolTip(tx("More options to the left"));
    m_right->setToolTip(tx("More options to the right"));
    layout->addWidget(m_left, 0, Qt::AlignVCenter);
    layout->addWidget(m_scroll, 1);
    layout->addWidget(m_right, 0, Qt::AlignVCenter);
    connect(m_left, &QAbstractButton::clicked, this, [this] { scrollBy(-200); });
    connect(m_right, &QAbstractButton::clicked, this, [this] { scrollBy(200); });
    m_hover.setInterval(16);
    connect(&m_hover, &QTimer::timeout, this, [this] { scrollBy(m_hoverStep); });
    connect(m_scroll->horizontalScrollBar(), &QScrollBar::rangeChanged, this, &OverflowStrip::updateArrows);
    connect(m_scroll->horizontalScrollBar(), &QScrollBar::valueChanged, this, &OverflowStrip::updateArrows);
    updateArrows();
}

int OverflowStrip::offset() const { return m_scroll->horizontalScrollBar()->value(); }

bool OverflowStrip::overflowing() const { return m_scroll->horizontalScrollBar()->maximum() > 0; }

void OverflowStrip::scrollBy(int dx) {
    QScrollBar* bar = m_scroll->horizontalScrollBar();
    bar->setValue(std::clamp(bar->value() + dx, 0, bar->maximum()));
    if (bar->value() == 0 || bar->value() == bar->maximum()) {
        m_hover.stop();
    }
}

void OverflowStrip::updateArrows() {
    // Never squeeze the content: minimum width = preferred width, scrolling handles the rest
    m_content->setMinimumWidth(m_content->sizeHint().width());
    const QScrollBar* bar = m_scroll->horizontalScrollBar();
    const bool overflow = bar->maximum() > 0;
    m_left->setVisible(overflow && bar->value() > 0);
    m_right->setVisible(overflow && bar->value() < bar->maximum());
}

bool OverflowStrip::eventFilter(QObject* watched, QEvent* event) {
    if (watched == m_left || watched == m_right) {
        if (event->type() == QEvent::Enter) {
            m_hoverStep = watched == m_left ? -6 : 6;
            m_hover.start();
        } else if (event->type() == QEvent::Leave || event->type() == QEvent::Hide) {
            m_hover.stop();
        }
    } else if (event->type() == QEvent::Wheel && overflowing()) {
        const auto* wheel = static_cast<QWheelEvent*>(event);
        const QPoint d = wheel->angleDelta();
        scrollBy(-(std::abs(d.x()) > std::abs(d.y()) ? d.x() : d.y()) / 2);
        return true;
    } else if (watched == m_content && event->type() == QEvent::LayoutRequest) {
        QTimer::singleShot(0, this, &OverflowStrip::updateArrows);
    }
    return QWidget::eventFilter(watched, event);
}

void OverflowStrip::resizeEvent(QResizeEvent* event) {
    QWidget::resizeEvent(event);
    updateArrows();
}

void OverflowStrip::paintEvent(QPaintEvent* /*event*/) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(Qt::NoPen);
    p.setBrush(themed(&ThemeColors::bgSubtle));
    p.drawRoundedRect(QRectF(rect()), 10, 10);
}

// --- StatusBar --------------------------------------------------------------------------------

namespace {

constexpr int kSliderSteps = 1000;

int sliderFromScale(double scale) {
    const double lo = std::log(tools::kMinZoom);
    const double hi = std::log(tools::kMaxZoom);
    return int(std::lround((std::log(std::clamp(scale, tools::kMinZoom, tools::kMaxZoom)) - lo) / (hi - lo) *
                           kSliderSteps));
}

double scaleFromSlider(int value) {
    const double lo = std::log(tools::kMinZoom);
    const double hi = std::log(tools::kMaxZoom);
    const double raw = std::exp(lo + (hi - lo) * value / kSliderSteps);
    // Snap to the nearest zoom level when it is close (more pleasant dragging).
    for (double preset : tools::zoomPresets()) {
        if (std::abs(std::log(raw / preset)) < 0.04) {
            return preset;
        }
    }
    return raw;
}

QLabel* statusLabel(QWidget* parent) {
    auto* l = new QLabel(parent);
    l->setFont(Theme::font(tokens::font::sizeSmall));
    l->setProperty("role", QStringLiteral("secondary"));
    return l;
}

class StatusIcon : public QWidget {
public:
    StatusIcon(const QString& name, QWidget* parent) : QWidget(parent), m_name(name) { setFixedSize(18, 18); }
    void setIconName(const QString& name) {
        m_name = name;
        update();
    }

protected:
    void paintEvent(QPaintEvent* /*event*/) override {
        QPainter p(this);
        paintIcon(p, m_name, QRectF(1.5, 1.5, 15, 15), themed(&ThemeColors::textSecondary));
    }

private:
    QString m_name;
};

} // namespace

StatusBar::StatusBar(ActionCatalog& actions, QWidget* parent)
    : QWidget(parent), m_hint(statusLabel(this)), m_selection(statusLabel(this)), m_cursor(statusLabel(this)),
      m_zoomChip(new Chip(this)), m_zoomSlider(new QSlider(Qt::Horizontal, this)) {
    setFixedHeight(m::statusBarHeight);
    auto* layout = new QHBoxLayout(this);
    layout->setContentsMargins(10, 0, 12, 0);
    layout->setSpacing(6);

    auto* hintIcon = new StatusIcon(QString(), this);
    hintIcon->setObjectName(QStringLiteral("hintIcon"));
    layout->addWidget(hintIcon);
    m_hint->setTextFormat(Qt::PlainText);
    m_hint->setMinimumWidth(40);
    m_hint->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    layout->addWidget(m_hint, 1);

    layout->addWidget(new StatusIcon(QStringLiteral("rectSelect"), this));
    m_selection->setMinimumWidth(QFontMetrics(m_selection->font()).horizontalAdvance(QStringLiteral("00000 × 00000")));
    layout->addWidget(m_selection);
    layout->addSpacing(8);
    layout->addWidget(new StatusIcon(QStringLiteral("cursorPos"), this));
    m_cursor->setMinimumWidth(QFontMetrics(m_cursor->font()).horizontalAdvance(QStringLiteral("-00000, -00000")));
    layout->addWidget(m_cursor);
    layout->addSpacing(4);

    m_unitChip = new Chip(this);
    m_unitChip->setCompact(true);
    m_unitChip->setValue(QStringLiteral("px"));
    m_unitChip->setToolTip(tx("Units"));
    m_unitChip->setObjectName(QStringLiteral("unitChip"));
    connect(m_unitChip, &QAbstractButton::clicked, this, [this, &actions] {
        QMenu menu(this);
        for (const char* id : {"VIEW-08-PX", "VIEW-08-IN", "VIEW-08-CM"}) {
            menu.addAction(actions.action(QString::fromLatin1(id)));
        }
        menu.exec(m_unitChip->mapToGlobal(QPoint(0, 0)) - QPoint(0, menu.sizeHint().height() + 4));
    });
    layout->addWidget(m_unitChip);
    layout->addWidget(new Divider(this));

    auto* zoomOut = new IconButton(QStringLiteral("minus"), IconButton::Variant::Ghost, this);
    zoomOut->setButtonSize(22);
    zoomOut->setIconSize(14);
    zoomOut->setAction(actions.action(QStringLiteral("VIEW-02")));
    layout->addWidget(zoomOut);

    m_zoomChip->setCompact(true);
    m_zoomChip->setShowChevron(false);
    m_zoomChip->setObjectName(QStringLiteral("zoomChip"));
    m_zoomChip->setToolTip(tx("Zoom level"));
    m_zoomChip->setMinimumWidth(QFontMetrics(Theme::font(tokens::font::sizeBody, tokens::font::weightMedium))
                                    .horizontalAdvance(QStringLiteral("3200 %")) +
                                20);
    layout->addWidget(m_zoomChip);
    connect(m_zoomChip, &QAbstractButton::clicked, this, [this, &actions] {
        QMenu menu(this);
        const auto presets = tools::zoomPresets();
        for (auto it = presets.rbegin(); it != presets.rend(); ++it) {
            const double preset = *it;
            menu.addAction(formatZoom(preset), this, [this, preset] { emit scaleRequested(preset); });
        }
        menu.addSeparator();
        menu.addAction(actions.action(QStringLiteral("VIEW-03")));
        menu.exec(m_zoomChip->mapToGlobal(QPoint(0, -menu.sizeHint().height() - 4)));
    });

    auto* zoomIn = new IconButton(QStringLiteral("plus"), IconButton::Variant::Ghost, this);
    zoomIn->setButtonSize(22);
    zoomIn->setIconSize(14);
    zoomIn->setAction(actions.action(QStringLiteral("VIEW-01")));
    layout->addWidget(zoomIn);

    m_zoomSlider->setRange(0, kSliderSteps);
    m_zoomSlider->setFixedWidth(110);
    m_zoomSlider->setFocusPolicy(Qt::NoFocus);
    m_zoomSlider->setAccessibleName(tx("Zoom"));
    layout->addSpacing(4);
    layout->addWidget(m_zoomSlider);
    connect(m_zoomSlider, &QSlider::sliderMoved, this, [this](int v) { emit scaleRequested(scaleFromSlider(v)); });
    connect(m_zoomSlider, &QSlider::actionTriggered, this, [this](int action) {
        if (action == QAbstractSlider::SliderPageStepAdd || action == QAbstractSlider::SliderPageStepSub ||
            action == QAbstractSlider::SliderSingleStepAdd || action == QAbstractSlider::SliderSingleStepSub) {
            emit scaleRequested(scaleFromSlider(m_zoomSlider->sliderPosition()));
        }
    });

    setCursorPosition(std::nullopt);
    setSelectionSize(std::nullopt);
    setScale(1.0);
}

QLabel* StatusBar::addExtraLabel(const QString& objectName) {
    auto* label = statusLabel(this);
    label->setObjectName(objectName);
    label->setTextFormat(Qt::PlainText);
    label->hide();
    // after the hint icon and the hint (index 0 and 1)
    static_cast<QHBoxLayout*>(layout())->insertWidget(2 + m_extraCount++, label);
    return label;
}

void StatusBar::setToolHint(const QString& iconName, const QString& text) {
    if (auto* icon = findChild<QWidget*>(QStringLiteral("hintIcon"))) {
        static_cast<StatusIcon*>(icon)->setIconName(iconName);
    }
    m_hint->setText(text);
    m_hint->setToolTip(text);
}

void StatusBar::setCursorPosition(std::optional<QPoint> pos) {
    m_lastCursor = pos;
    m_cursor->setText(pos ? QStringLiteral("%1, %2").arg(formatMeasure(pos->x(), m_unit, m_dpi),
                                                         formatMeasure(pos->y(), m_unit, m_dpi))
                          : QStringLiteral("–"));
}

void StatusBar::setSelectionSize(std::optional<QSize> size) {
    m_lastSelection = size;
    m_selection->setText(size ? QStringLiteral("%1 × %2").arg(formatMeasure(size->width(), m_unit, m_dpi),
                                                             formatMeasure(size->height(), m_unit, m_dpi))
                              : QStringLiteral("–"));
}

void StatusBar::setUnit(MeasurementUnit unit, double dpi) {
    m_unit = unit;
    m_dpi = dpi > 0 ? dpi : 96;
    m_unitChip->setValue(unitSuffix(unit));
    setCursorPosition(m_lastCursor);
    setSelectionSize(m_lastSelection);
}

// --- Units and rulers -------------------------------------------------------------------------

QString unitSuffix(MeasurementUnit unit) {
    switch (unit) {
    case MeasurementUnit::Inch:
        return QStringLiteral("in");
    case MeasurementUnit::Centimeter:
        return QStringLiteral("cm");
    default:
        return QStringLiteral("px");
    }
}

double toUnit(double pixels, MeasurementUnit unit, double dpi) {
    switch (unit) {
    case MeasurementUnit::Inch:
        return pixels / dpi;
    case MeasurementUnit::Centimeter:
        return pixels / dpi * 2.54;
    default:
        return pixels;
    }
}

QString formatMeasure(double pixels, MeasurementUnit unit, double dpi) {
    if (unit == MeasurementUnit::Pixel) {
        return QString::number(qRound64(pixels));
    }
    return QLocale(QLocale::German).toString(toUnit(pixels, unit, dpi), 'f', 2);
}

Ruler::Ruler(Qt::Orientation orientation, render::CanvasView* canvas, QWidget* parent)
    : QWidget(parent), m_orientation(orientation), m_canvas(canvas) {
    setObjectName(orientation == Qt::Horizontal ? QStringLiteral("rulerTop") : QStringLiteral("rulerLeft"));
    // Every repaint of the canvas (zoom, scrolling, size) makes the ruler follow.
    canvas->viewport()->installEventFilter(this);
}

void Ruler::setUnit(MeasurementUnit unit, double dpi) {
    m_unit = unit;
    m_dpi = dpi > 0 ? dpi : 96;
    update();
}

void Ruler::setMarker(std::optional<double> docPos) {
    if (m_marker != docPos) {
        m_marker = docPos;
        update();
    }
}

void Ruler::setHighlight(std::optional<std::pair<double, double>> range) {
    if (m_highlight != range) {
        m_highlight = range;
        update();
    }
}

bool Ruler::eventFilter(QObject* watched, QEvent* event) {
    if (event->type() == QEvent::Paint && isVisible()) {
        update();
    }
    return QWidget::eventFilter(watched, event);
}

double Ruler::viewToRuler(double v) const {
    const QPoint origin = m_canvas->viewport()->mapTo(window(), QPoint(0, 0)) - mapTo(window(), QPoint(0, 0));
    return v + (m_orientation == Qt::Horizontal ? origin.x() : origin.y());
}

void Ruler::paintEvent(QPaintEvent* /*event*/) {
    QPainter p(this);
    const bool horizontal = m_orientation == Qt::Horizontal;
    const int length = horizontal ? width() : height();
    const int thick = horizontal ? height() : width();
    p.fillRect(rect(), themed(&ThemeColors::bgToolbar));
    p.setPen(themed(&ThemeColors::borderSubtle));
    if (horizontal) {
        p.drawLine(0, height() - 1, width(), height() - 1);
    } else {
        p.drawLine(width() - 1, 0, width() - 1, height());
    }
    if (!m_canvas->document()) {
        return;
    }
    auto pos = [&](double doc) {
        const QPointF v = m_canvas->docToView(horizontal ? QPointF(doc, 0) : QPointF(0, doc));
        return viewToRuler(horizontal ? v.x() : v.y());
    };
    // Selection range
    if (m_highlight) {
        const double a = pos(m_highlight->first);
        const double b = pos(m_highlight->second);
        QColor c = themed(&ThemeColors::accent);
        c.setAlpha(50);
        p.fillRect(horizontal ? QRectF(a, 0, b - a, thick - 1) : QRectF(0, a, thick - 1, b - a), c);
    }
    // Ticks: major tick spacing 1/2/5 · 10^k units, at least 50 px
    const double pxPerUnit = std::abs(pos(m_unit == MeasurementUnit::Pixel ? 1.0
                                          : m_unit == MeasurementUnit::Inch ? m_dpi
                                                                             : m_dpi / 2.54) -
                                      pos(0));
    if (pxPerUnit <= 0) {
        return;
    }
    double step = 1;
    for (double decade = 1e-3;; decade *= 10) {
        bool found = false;
        for (const double f : {1.0, 2.0, 5.0}) {
            if (f * decade * pxPerUnit >= 50) {
                step = f * decade;
                found = true;
                break;
            }
        }
        if (found || decade > 1e7) {
            break;
        }
    }
    const int minor = (std::fmod(step / std::pow(10, std::floor(std::log10(step))), 2.0) == 0) ? 4 : 5;
    const double origin = pos(0);
    const double first = std::floor((0 - origin) / (step * pxPerUnit)) * step;
    p.setFont(Theme::font(tokens::font::sizeCaption - 1, tokens::font::weightRegular));
    const QColor tick = themed(&ThemeColors::textSecondary);
    const QLocale locale(QLocale::German);
    for (double u = first;; u += step) {
        const double x = origin + u * pxPerUnit;
        if (x > length) {
            break;
        }
        p.setPen(tick);
        if (horizontal) {
            p.drawLine(QPointF(x, 0), QPointF(x, thick - 1));
        } else {
            p.drawLine(QPointF(0, x), QPointF(thick - 1, x));
        }
        for (int k = 1; k < minor; ++k) {
            const double m = x + k * step * pxPerUnit / minor;
            const double len = (minor == 4 && k == 2) ? thick * 0.45 : thick * 0.25;
            if (horizontal) {
                p.drawLine(QPointF(m, thick - 1 - len), QPointF(m, thick - 1));
            } else {
                p.drawLine(QPointF(thick - 1 - len, m), QPointF(thick - 1, m));
            }
        }
        const double rounded = std::abs(u) < step * 1e-6 ? 0.0 : u;
        const QString label = locale.toString(rounded, 'g', 6);
        if (horizontal) {
            p.drawText(QRectF(x + 3, 1, 80, thick * 0.6), Qt::AlignLeft | Qt::AlignTop, label);
        } else {
            p.save();
            p.translate(1, x + 3);
            p.rotate(90);
            p.drawText(QRectF(0, -thick + 2, 80, thick * 0.6), Qt::AlignLeft | Qt::AlignTop, label);
            p.restore();
        }
    }
    // Mouse marker

    if (m_marker) {
        const double x = pos(*m_marker);
        p.setPen(QPen(themed(&ThemeColors::accent), 1));
        if (horizontal) {
            p.drawLine(QPointF(x, 0), QPointF(x, thick - 1));
        } else {
            p.drawLine(QPointF(0, x), QPointF(thick - 1, x));
        }
    }
}

void StatusBar::setScale(double scale) {
    m_zoomChip->setValue(formatZoom(scale));
    const QSignalBlocker block(m_zoomSlider);
    if (!m_zoomSlider->isSliderDown()) {
        m_zoomSlider->setValue(sliderFromScale(scale));
    }
}

void StatusBar::setZoomEnabled(bool enabled) {
    m_zoomChip->setEnabled(enabled);
    m_zoomSlider->setEnabled(enabled);
}

void StatusBar::paintEvent(QPaintEvent* /*event*/) {
    QPainter p(this);
    p.fillRect(rect(), themed(&ThemeColors::bgWindow));
    p.fillRect(QRect(0, 0, width(), 1), themed(&ThemeColors::borderSubtle));
}

} // namespace zen::ui
