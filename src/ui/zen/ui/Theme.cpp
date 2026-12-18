// SPDX-License-Identifier: GPL-3.0-or-later
#include <zen/ui/Theme.h>

#include <QApplication>
#include <QPalette>
#include <QMenu>
#include <QProxyStyle>
#include <QStyleFactory>

namespace zen::ui {

namespace {

/// Fusion with small adjustments: menus with a transparent window background so that the
/// rounded corners from the stylesheet look clean.
class ZenStyle : public QProxyStyle {
public:
    ZenStyle() : QProxyStyle(QStyleFactory::create(QStringLiteral("Fusion"))) {}

    void polish(QWidget* widget) override {
        if (qobject_cast<QMenu*>(widget)) {
            widget->setAttribute(Qt::WA_TranslucentBackground);
            widget->setWindowFlag(Qt::FramelessWindowHint);
            widget->setWindowFlag(Qt::NoDropShadowWindowHint);
        }
        QProxyStyle::polish(widget);
    }

    int styleHint(StyleHint hint, const QStyleOption* option, const QWidget* widget,
                  QStyleHintReturn* returnData) const override {
        if (hint == SH_Menu_SubMenuPopupDelay) {
            return 150;
        }
        if (hint == SH_UnderlineShortcut) {
            return 0; // Access keys work without being permanently underlined.
        }
        return QProxyStyle::styleHint(hint, option, widget, returnData);
    }
};

} // namespace

namespace {

ThemeKind g_kind = ThemeKind::Light;
tokens::ThemeColors g_colors = tokens::kLight;
std::optional<QColor> g_accent;
bool g_systemTitleBar = false;

std::uint32_t argbOf(const QColor& c) { return c.rgba(); }

QColor mix(const QColor& a, const QColor& b, double t) {
    return QColor::fromRgbF(float(a.redF() * (1 - t) + b.redF() * t), float(a.greenF() * (1 - t) + b.greenF() * t),
                            float(a.blueF() * (1 - t) + b.blueF() * t));
}

QString css(std::uint32_t argb) {
    const QColor c = Theme::fromArgb(argb);
    if (c.alpha() == 255) {
        return c.name(QColor::HexRgb);
    }
    return QStringLiteral("rgba(%1,%2,%3,%4)").arg(c.red()).arg(c.green()).arg(c.blue()).arg(c.alpha());
}

QFont::Weight qtWeight(int cssWeight) {
    if (cssWeight >= 600) {
        return QFont::DemiBold;
    }
    if (cssWeight >= 500) {
        return QFont::Medium;
    }
    return QFont::Normal;
}

} // namespace

QColor Theme::fromArgb(std::uint32_t argb) {
    return QColor::fromRgba(argb);
}

QColor Theme::color(ColorToken token) { return fromArgb(colors().*token); }

const tokens::ThemeColors& Theme::colors() { return g_colors; }

std::optional<QColor> Theme::accentOverride() { return g_accent; }

tokens::ThemeColors Theme::withAccent(const tokens::ThemeColors& base, ThemeKind kind, const QColor& accent) {
    tokens::ThemeColors c = base;
    const QColor white(Qt::white);
    const QColor panel = fromArgb(base.bgPanel);
    c.accent = argbOf(accent);
    c.accentHover = argbOf(mix(accent, white, 0.12));
    // Lighter on a dark background so that text in the accent color stays readable
    c.accentFg = argbOf(kind == ThemeKind::Dark ? mix(accent, white, 0.4) : accent);
    const double luminance = 0.2126 * accent.redF() + 0.7152 * accent.greenF() + 0.0722 * accent.blueF();
    c.accentText = argbOf(luminance > 0.6 ? QColor(Qt::black) : white);
    c.bgSelected = argbOf(mix(panel, accent, kind == ThemeKind::Dark ? 0.3 : 0.12));
    return c;
}

ThemeKind Theme::kind() { return g_kind; }

ThemeKind Theme::detectSystem() {
    // Qt 6.4 does not know QStyleHints::colorScheme() yet → brightness of the system palette.
    const QPalette pal = QGuiApplication::palette();
    return pal.color(QPalette::Window).lightness() < 128 ? ThemeKind::Dark : ThemeKind::Light;
}

bool Theme::systemTitleBar() { return g_systemTitleBar; }
void Theme::setSystemTitleBar(bool enabled) { g_systemTitleBar = enabled; }

QFont Theme::font(int pixelSize, int weight) {
    QFont f;
    f.setFamilies({QStringLiteral("Inter"), QStringLiteral("Noto Sans"), QStringLiteral("Cantarell")});
    f.setPixelSize(pixelSize);
    f.setWeight(qtWeight(weight));
    f.setHintingPreference(QFont::PreferNoHinting);
    return f;
}

QFont Theme::captionFont() {
    QFont f = font(tokens::font::sizeCaption, tokens::font::weightSemibold);
    f.setCapitalization(QFont::AllUppercase);
    f.setLetterSpacing(QFont::AbsoluteSpacing, 0.6);
    return f;
}

render::CanvasColors Theme::canvasColors() {
    const auto& c = colors();
    render::CanvasColors cc;
    cc.background = fromArgb(c.bgCanvasArea);
    cc.dots = fromArgb(c.canvasDots);
    cc.imageShadow = fromArgb(c.imageShadow);
    cc.panelShadow = fromArgb(c.shadow);
    cc.checkerA = fromArgb(c.checkerA);
    cc.checkerB = fromArgb(c.checkerB);
    cc.handleBorder = fromArgb(c.accent);
    return cc;
}

void Theme::apply(ThemeKind kind, std::optional<QColor> accent) {
    g_kind = kind;
    g_accent = accent;
    const tokens::ThemeColors& base = kind == ThemeKind::Dark ? tokens::kDark : tokens::kLight;
    g_colors = accent ? withAccent(base, kind, *accent) : base;
    const auto& c = colors();
    auto* app = qobject_cast<QApplication*>(QCoreApplication::instance());
    if (!app) {
        return;
    }
    app->setStyle(new ZenStyle);

    QPalette pal;
    pal.setColor(QPalette::Window, fromArgb(c.bgWindow));
    pal.setColor(QPalette::WindowText, fromArgb(c.textPrimary));
    pal.setColor(QPalette::Base, fromArgb(c.bgControl));
    pal.setColor(QPalette::AlternateBase, fromArgb(c.bgSubtle));
    pal.setColor(QPalette::Text, fromArgb(c.textPrimary));
    pal.setColor(QPalette::Button, fromArgb(c.bgControl));
    pal.setColor(QPalette::ButtonText, fromArgb(c.textPrimary));
    pal.setColor(QPalette::Highlight, fromArgb(c.accent));
    pal.setColor(QPalette::HighlightedText, fromArgb(c.accentText));
    pal.setColor(QPalette::ToolTipBase, fromArgb(c.textPrimary));
    pal.setColor(QPalette::ToolTipText, fromArgb(c.bgWindow));
    pal.setColor(QPalette::PlaceholderText, fromArgb(c.textSecondary));
    pal.setColor(QPalette::Link, fromArgb(c.accentFg));
    for (auto role : {QPalette::WindowText, QPalette::Text, QPalette::ButtonText}) {
        pal.setColor(QPalette::Disabled, role, fromArgb(c.textDisabled));
    }
    app->setPalette(pal);
    app->setFont(font(tokens::font::sizeBody));
    app->setStyleSheet(styleSheet(c));
}

QString Theme::styleSheet(const tokens::ThemeColors& c) {
    using namespace tokens::metrics;
    QString s = QStringLiteral(R"(
QWidget { color: %textPrimary; }
QMainWindow, QDialog { background: %bgWindow; }
QToolTip { background: %textPrimary; color: %bgWindow; border: none; border-radius: 6px; padding: 4px 8px; }

QMenuBar { background: transparent; border: none; }
QMenuBar::item { background: transparent; padding: 4px 10px; border-radius: 6px; }
QMenuBar::item:selected, QMenuBar::item:pressed { background: %bgControl; }
QMenu { background: %bgElevated; border: 1px solid %borderSubtle; border-radius: 10px; padding: 6px; }
QMenu::item { padding: 6px 32px 6px 10px; border-radius: 6px; background: transparent; }
QMenu::item:selected { background: %bgSelected; color: %accentFg; }
QMenu::item:disabled { color: %textDisabled; }
QMenu::item:disabled:selected { background: %bgControl; color: %textDisabled; }
QMenu::separator { height: 1px; background: %borderSubtle; margin: 5px 8px; }
QMenu::icon { padding-left: 10px; }
QMenu::right-arrow { width: 10px; height: 10px; }

QPushButton { background: %bgControl; border: none; border-radius: @buttonRadiuspx; min-height: @buttonHeightpx;
              padding: 0 18px; font-weight: 500; }
QPushButton:hover { background: %bgControlHover; }
QPushButton:pressed { background: %bgControlPressed; }
QPushButton:disabled { color: %textDisabled; }
QPushButton[primary="true"] { background: %accent; color: %accentText; }
QPushButton[primary="true"]:hover { background: %accentHover; }
QPushButton:focus { outline: none; }

QLineEdit, QSpinBox, QDoubleSpinBox, QComboBox {
    background: %bgControl; border: 2px solid transparent; border-radius: @controlRadiuspx;
    min-height: 24px; padding: 0 8px; selection-background-color: %accent; selection-color: %accentText; }
QLineEdit:focus, QSpinBox:focus, QDoubleSpinBox:focus, QComboBox:focus { border-color: %accent; }
QLineEdit:disabled, QSpinBox:disabled, QDoubleSpinBox:disabled, QComboBox:disabled { color: %textDisabled; }
QSpinBox::up-button, QSpinBox::down-button, QDoubleSpinBox::up-button, QDoubleSpinBox::down-button {
    width: 0; border: none; }
QComboBox::drop-down { border: none; width: 22px; }
QComboBox QAbstractItemView { background: %bgElevated; border: 1px solid %borderSubtle; border-radius: 8px;
    padding: 4px; outline: 0; selection-background-color: %bgSelected; selection-color: %accentFg; }

QScrollBar:vertical { background: transparent; width: 12px; margin: 2px; }
QScrollBar:horizontal { background: transparent; height: 12px; margin: 2px; }
QScrollBar::handle:vertical { background: %borderControl; border-radius: 4px; min-height: 40px; margin: 0 2px; }
QScrollBar::handle:horizontal { background: %borderControl; border-radius: 4px; min-width: 40px; margin: 2px 0; }
QScrollBar::handle:hover { background: %textDisabled; }
QScrollBar::add-line, QScrollBar::sub-line { width: 0; height: 0; border: none; }
QScrollBar::add-page, QScrollBar::sub-page { background: transparent; }
QAbstractScrollArea::corner { background: transparent; }

QSlider::groove:horizontal { height: 4px; background: %bgControlPressed; border-radius: 2px; }
QSlider::sub-page:horizontal { background: %accent; border-radius: 2px; }
QSlider::handle:horizontal { background: #FFFFFF; border: 1px solid %borderControl; width: 14px; height: 14px;
                             margin: -6px 0; border-radius: 8px; }
QSlider::handle:horizontal:hover { border-color: %accent; }
QSlider::sub-page:horizontal:disabled { background: %borderControl; }
QSlider::handle:horizontal:disabled { background: %bgControl; border-color: %borderSubtle; }
QCheckBox:disabled, QRadioButton:disabled { color: %textDisabled; }

QListWidget#settingsNav { background: transparent; border: none; outline: 0; }
QListWidget#settingsNav::item { padding: 7px 8px; border-radius: 8px; color: %textPrimary; }
QListWidget#settingsNav::item:hover { background: %bgControlHover; }
QListWidget#settingsNav::item:selected { background: %bgSelected; color: %accentFg; }
QLabel[role="secondary"] { color: %textSecondary; }
QLabel[role="secondary"]:disabled { color: %textDisabled; }
QLabel[role="small"] { color: %textSecondary; font-size: @smallpx; }
)");
    const std::pair<const char*, std::uint32_t> colorVars[] = {
        {"%textPrimary", c.textPrimary},       {"%textSecondary", c.textSecondary},
        {"%textDisabled", c.textDisabled},     {"%bgWindow", c.bgWindow},
        {"%bgSubtle", c.bgSubtle},             {"%bgControlHover", c.bgControlHover},
        {"%bgControlPressed", c.bgControlPressed}, {"%bgControl", c.bgControl},
        {"%bgElevated", c.bgElevated},         {"%bgSelected", c.bgSelected},
        {"%borderSubtle", c.borderSubtle},     {"%borderControl", c.borderControl},
        {"%accentHover", c.accentHover},       {"%accentText", c.accentText},
        {"%accentFg", c.accentFg},             {"%accent", c.accent},
    };
    // Replace longer names first so that e.g. %bgControl does not hit %bgControlHover.
    for (const auto& [name, value] : colorVars) {
        s.replace(QLatin1String(name), css(value));
    }
    s.replace(QLatin1String("@buttonRadius"), QString::number(buttonRadius));
    s.replace(QLatin1String("@buttonHeight"), QString::number(buttonHeight));
    s.replace(QLatin1String("@controlRadius"), QString::number(controlRadius));
    s.replace(QLatin1String("@small"), QString::number(tokens::font::sizeSmall));
    return s;
}

} // namespace zen::ui
