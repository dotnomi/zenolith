// SPDX-License-Identifier: GPL-3.0-or-later
#include <zen/ui/Widgets.h>

#include <zen/ui/LineIcon.h>
#include <zen/ui/Theme.h>
#include <zen/ui/Translate.h>

#include <QAbstractSlider>
#include <QAbstractSpinBox>
#include <QAction>
#include <QApplication>
#include <QComboBox>
#include <QEvent>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLineEdit>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QSpinBox>
#include <QWheelEvent>

namespace zen::ui {

using tokens::ThemeColors;
namespace m = tokens::metrics;

// --- IconButton -------------------------------------------------------------------------------

IconButton::IconButton(const QString& iconName, Variant variant, QWidget* parent)
    : QAbstractButton(parent), m_iconName(iconName), m_variant(variant) {
    switch (variant) {
    case Variant::Tool:
        m_size = m::toolButtonSize;
        m_iconSize = m::iconSize;
        break;
    case Variant::Window:
        m_size = m::windowButtonSize;
        m_iconSize = 12;
        break;
    case Variant::Segment:
        m_size = 30;
        m_iconSize = 16;
        break;
    case Variant::Ghost:
        m_size = m::ghostButtonSize;
        m_iconSize = m::iconSize;
        break;
    }
    setFocusPolicy(Qt::TabFocus);
    setCursor(Qt::ArrowCursor);
    setAttribute(Qt::WA_Hover);
    setFixedSize(sizeHint());
}

void IconButton::setIconName(const QString& name) {
    m_iconName = name;
    update();
}

void IconButton::setButtonSize(int size) {
    m_size = size;
    setFixedSize(sizeHint()); // exact even without a layout (e.g. in the chain bracket)
    update();
}

void IconButton::setIconSize(int size) {
    m_iconSize = size;
    update();
}

QSize IconButton::sizeHint() const {
    return m_variant == Variant::Segment ? QSize(m_size + 2, m_size - 6) : QSize(m_size, m_size);
}

void IconButton::setAction(QAction* action) {
    if (m_action) {
        disconnect(m_action, nullptr, this, nullptr);
        disconnect(this, nullptr, m_action, nullptr);
    }
    m_action = action;
    if (!action) {
        return;
    }
    connect(this, &QAbstractButton::clicked, action, [action] { action->trigger(); });
    connect(action, &QAction::changed, this, &IconButton::syncFromAction);
    connect(action, &QAction::toggled, this, &IconButton::syncFromAction);
    syncFromAction();
}

void IconButton::syncFromAction() {
    if (!m_action) {
        return;
    }
    setEnabled(m_action->isEnabled());
    setCheckable(m_action->isCheckable());
    setChecked(m_action->isChecked());
    QString tip = m_action->text().remove(u'&');
    tip.remove(QStringLiteral("…"));
    if (!m_action->shortcut().isEmpty()) {
        tip += QStringLiteral(" · ") + m_action->shortcut().toString(QKeySequence::NativeText);
    }
    setToolTip(tip);
    setAccessibleName(m_action->text().remove(u'&'));
}

void IconButton::enterEvent(QEnterEvent* event) {
    m_hover = true;
    update();
    QAbstractButton::enterEvent(event);
}

void IconButton::leaveEvent(QEvent* event) {
    m_hover = false;
    update();
    QAbstractButton::leaveEvent(event);
}

namespace {
QColor mixColors(const QColor& a, const QColor& b, double t) {
    return QColor::fromRgbF(float(a.redF() + (b.redF() - a.redF()) * t), float(a.greenF() + (b.greenF() - a.greenF()) * t),
                            float(a.blueF() + (b.blueF() - a.blueF()) * t));
}
} // namespace

void IconButton::paintEvent(QPaintEvent* /*event*/) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QRectF r = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);
    const bool on = isChecked() && isEnabled();
    const bool pressed = isDown() && isEnabled();
    const bool hover = m_hover && isEnabled();
    QColor iconColor = Theme::color(&ThemeColors::icon);
    if (!isEnabled()) {
        iconColor = Theme::color(&ThemeColors::textDisabled);
    }

    p.setPen(Qt::NoPen);
    switch (m_variant) {
    case Variant::Tool:
        if (on) {
            p.setBrush(Theme::color(&ThemeColors::accent));
            p.drawRoundedRect(r, m::buttonRadius, m::buttonRadius);
            iconColor = Theme::color(&ThemeColors::accentText);
        } else if (pressed || hover) {
            p.setBrush(Theme::color(pressed ? &ThemeColors::bgControlPressed : &ThemeColors::bgControlHover));
            p.drawRoundedRect(r, m::buttonRadius, m::buttonRadius);
        }
        break;
    case Variant::Ghost:
        if (on) {
            // Active and hovered: a stronger tint, so it is clear that a click turns it off
            const QColor selected = Theme::color(&ThemeColors::bgSelected);
            p.setBrush(pressed || hover ? mixColors(selected, Theme::color(&ThemeColors::accent), pressed ? 0.32 : 0.18)
                                        : selected);
            p.drawRoundedRect(r, m::buttonRadius, m::buttonRadius);
            iconColor = Theme::color(&ThemeColors::accentFg);
        } else if (pressed || hover) {
            p.setBrush(Theme::color(pressed ? &ThemeColors::bgControlPressed : &ThemeColors::bgControlHover));
            p.drawRoundedRect(r, m::buttonRadius, m::buttonRadius);
        }
        break;
    case Variant::Segment:
        if (on) {
            p.setBrush(Theme::color(&ThemeColors::bgElevated));
            p.drawRoundedRect(r, m::controlRadius, m::controlRadius);
            iconColor = Theme::color(&ThemeColors::accentFg);
        } else if (pressed || hover) {
            p.setBrush(Theme::color(&ThemeColors::bgControlHover));
            p.drawRoundedRect(r, m::controlRadius, m::controlRadius);
        }
        break;
    case Variant::Window: {
        QColor bg = Theme::color(&ThemeColors::bgControl);
        if (hover || pressed) {
            bg = m_iconName == QLatin1String("close") ? Theme::color(&ThemeColors::danger)
                                                      : Theme::color(&ThemeColors::bgControlPressed);
        }
        p.setBrush(bg);
        p.drawEllipse(r);
        iconColor = (hover && m_iconName == QLatin1String("close")) ? QColor(Qt::white)
                                                                    : Theme::color(&ThemeColors::textPrimary);
        break;
    }
    }
    const QRectF iconRect(QPointF(width() - m_iconSize, height() - m_iconSize) / 2.0, QSizeF(m_iconSize, m_iconSize));
    paintIcon(p, m_iconName, iconRect, iconColor);

    // Focus ring only with keyboard use (like :focus-visible).
    if (hasFocus() && window()->testAttribute(Qt::WA_KeyboardFocusChange)) {
        p.setPen(QPen(Theme::color(&ThemeColors::accent), m::focusRing));
        p.setBrush(Qt::NoBrush);
        p.drawRoundedRect(QRectF(rect()).adjusted(1, 1, -1, -1), m::buttonRadius, m::buttonRadius);
    }
}

// --- SegmentGroup -----------------------------------------------------------------------------

SegmentGroup::SegmentGroup(QWidget* parent) : QWidget(parent), m_layout(new QHBoxLayout(this)) {
    m_layout->setContentsMargins(2, 2, 2, 2);
    m_layout->setSpacing(0);
}

IconButton* SegmentGroup::addButton(const QString& iconName, QAction* action) {
    auto* b = new IconButton(iconName, IconButton::Variant::Segment, this);
    if (action) {
        b->setAction(action);
    }
    m_layout->addWidget(b);
    return b;
}

void SegmentGroup::paintEvent(QPaintEvent* /*event*/) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(Qt::NoPen);
    p.setBrush(Theme::color(&ThemeColors::bgControl));
    p.drawRoundedRect(QRectF(rect()), m::controlRadius + 2, m::controlRadius + 2);
}

// --- Chip -------------------------------------------------------------------------------------

Chip::Chip(QWidget* parent) : QAbstractButton(parent) {
    setFocusPolicy(Qt::TabFocus);
    setAttribute(Qt::WA_Hover);
}

void Chip::setIconName(const QString& name) {
    m_iconName = name;
    updateGeometry();
    update();
}

void Chip::setLabel(const QString& label) {
    m_label = label;
    updateGeometry();
    update();
}

void Chip::setValue(const QString& value) {
    m_value = value;
    setAccessibleName(m_label.isEmpty() ? value : m_label + QLatin1Char(' ') + value);
    updateGeometry();
    update();
}

void Chip::setAccent(bool accent) {
    m_accent = accent;
    update();
}

void Chip::setShowChevron(bool show) {
    m_chevron = show;
    updateGeometry();
    update();
}

void Chip::setCompact(bool compact) {
    m_compact = compact;
    updateGeometry();
    update();
}

QSize Chip::sizeHint() const {
    const QFontMetrics label(Theme::font(tokens::font::sizeBody));
    const QFontMetrics value(Theme::font(tokens::font::sizeBody, tokens::font::weightMedium));
    int w = 10;
    if (!m_iconName.isEmpty()) {
        w += 22;
    }
    if (!m_label.isEmpty()) {
        w += label.horizontalAdvance(m_label) + 6;
    }
    w += value.horizontalAdvance(m_value);
    w += m_chevron ? 28 : 10;
    return {w, m_compact ? 22 : m::controlHeight};
}

void Chip::enterEvent(QEnterEvent* event) {
    m_hover = true;
    update();
    QAbstractButton::enterEvent(event);
}

void Chip::leaveEvent(QEvent* event) {
    m_hover = false;
    update();
    QAbstractButton::leaveEvent(event);
}

void Chip::paintEvent(QPaintEvent* /*event*/) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QRectF r(rect());
    QColor bg = Theme::color(m_accent ? &ThemeColors::bgSelected : &ThemeColors::bgControl);
    if (isEnabled() && (m_hover || isDown())) {
        bg = m_accent ? mixColors(bg, Theme::color(&ThemeColors::accent), isDown() ? 0.32 : 0.18)
                      : Theme::color(isDown() ? &ThemeColors::bgControlPressed : &ThemeColors::bgControlHover);
    }
    p.setPen(Qt::NoPen);
    p.setBrush(bg);
    const qreal radius = m_accent ? m::controlRadius + 1 : m::controlRadius;
    p.drawRoundedRect(r, radius, radius);

    const QColor fg = !isEnabled() ? Theme::color(&ThemeColors::textDisabled)
                      : m_accent   ? Theme::color(&ThemeColors::accentFg)
                                   : Theme::color(&ThemeColors::textPrimary);
    const QColor secondary = isEnabled() ? Theme::color(&ThemeColors::textSecondary) : fg;
    qreal x = 10;
    if (!m_iconName.isEmpty()) {
        paintIcon(p, m_iconName, QRectF(x - 2, (height() - 16) / 2.0, 16, 16),
                  m_accent ? fg : Theme::color(&ThemeColors::icon));
        x += 22;
    }
    if (!m_label.isEmpty()) {
        p.setFont(Theme::font(tokens::font::sizeBody));
        p.setPen(secondary);
        const int w = p.fontMetrics().horizontalAdvance(m_label);
        p.drawText(QRectF(x, 0, w + 1, height()), Qt::AlignVCenter | Qt::AlignLeft, m_label);
        x += w + 6;
    }
    p.setFont(Theme::font(tokens::font::sizeBody, tokens::font::weightMedium));
    p.setPen(fg);
    p.drawText(QRectF(x, 0, width() - x, height()), Qt::AlignVCenter | Qt::AlignLeft, m_value);
    if (m_chevron) {
        paintIcon(p, QStringLiteral("chevronDown"), QRectF(width() - 22, (height() - 14) / 2.0, 14, 14),
                  m_accent ? fg : secondary);
    }
}

// --- OptionSpin -------------------------------------------------------------------------------

OptionSpin::OptionSpin(const QString& label, int minimum, int maximum, const QString& suffix, QWidget* parent)
    : QWidget(parent), m_spin(new QSpinBox(this)) {
    setFixedHeight(m::controlHeight);
    setAttribute(Qt::WA_Hover); // repaint on enter/leave: hover background like the other chips
    auto* layout = new QHBoxLayout(this);
    layout->setContentsMargins(10, 0, 2, 0);
    layout->setSpacing(4);
    auto* text = new QLabel(label, this);
    text->setProperty("role", QStringLiteral("secondary"));
    layout->addWidget(text);
    m_spin->setRange(minimum, maximum);
    m_spin->setSuffix(suffix);
    m_spin->setButtonSymbols(QAbstractSpinBox::NoButtons);
    m_spin->setFrame(false);
    m_spin->setAccessibleName(label);
    m_spin->setFont(Theme::font(tokens::font::sizeBody, tokens::font::weightMedium));
    m_spin->setStyleSheet(QStringLiteral("QSpinBox { background: transparent; border: none; padding: 0; min-height: 0; }"));
    m_spin->setFixedWidth(QFontMetrics(m_spin->font()).horizontalAdvance(QString::number(maximum) + suffix) + 8);
    layout->addWidget(m_spin);
    auto* more = new IconButton(QStringLiteral("chevronDown"), IconButton::Variant::Ghost, this);
    more->setButtonSize(24);
    more->setIconSize(14);
    more->setToolTip(tx("Presets"));
    more->setFocusPolicy(Qt::NoFocus);
    layout->addWidget(more);
    connect(m_spin, &QSpinBox::valueChanged, this, &OptionSpin::valueChanged);
    connect(more, &QAbstractButton::clicked, this, [this, more] {
        if (m_presets.isEmpty()) {
            return;
        }
        QMenu menu(this);
        for (int preset : m_presets) {
            QAction* a = menu.addAction(QString::number(preset) + m_spin->suffix());
            a->setCheckable(true);
            a->setChecked(preset == m_spin->value());
            connect(a, &QAction::triggered, this, [this, preset] { m_spin->setValue(preset); });
        }
        menu.exec(more->mapToGlobal(QPoint(0, more->height() + 6)));
    });
}

void OptionSpin::setValue(int value) { m_spin->setValue(value); }
int OptionSpin::value() const { return m_spin->value(); }

void OptionSpin::paintEvent(QPaintEvent* /*event*/) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(Qt::NoPen);
    p.setBrush(Theme::color(underMouse() && isEnabled() ? &ThemeColors::bgControlHover : &ThemeColors::bgControl));
    p.drawRoundedRect(QRectF(rect()), m::controlRadius, m::controlRadius);
    if (m_spin->hasFocus()) {
        p.setPen(QPen(Theme::color(&ThemeColors::accent), 1.5));
        p.setBrush(Qt::NoBrush);
        p.drawRoundedRect(QRectF(rect()).adjusted(0.75, 0.75, -0.75, -0.75), m::controlRadius, m::controlRadius);
    }
}

// --- OptionSlider -----------------------------------------------------------------------------

namespace {
constexpr int kSliderTrack = 88;
}

OptionSlider::OptionSlider(const QString& label, int minimum, int maximum, const QString& unit, QWidget* parent)
    : QWidget(parent), m_label(label), m_unit(unit), m_min(minimum), m_max(maximum), m_value(minimum) {
    setFixedHeight(m::controlHeight);
    setFocusPolicy(Qt::StrongFocus);
    setCursor(Qt::PointingHandCursor);
    setAttribute(Qt::WA_Hover);
    setAccessibleName(label);
    setFixedWidth(sizeHint().width());
}

QSize OptionSlider::sizeHint() const {
    const QFontMetrics label(Theme::font(tokens::font::sizeBody));
    const QFontMetrics value(Theme::font(tokens::font::sizeBody, tokens::font::weightMedium));
    const int valueWidth = value.horizontalAdvance(QString::number(m_max) + m_unit);
    return {10 + label.horizontalAdvance(m_label) + 10 + kSliderTrack + 12 + valueWidth + 10, m::controlHeight};
}

QRectF OptionSlider::trackRect() const {
    const QFontMetrics label(Theme::font(tokens::font::sizeBody));
    const double x = 10 + label.horizontalAdvance(m_label) + 10;
    return {x, height() / 2.0 - 2, double(kSliderTrack), 4};
}

void OptionSlider::setValue(int value) {
    value = std::clamp(value, m_min, m_max);
    if (value == m_value) {
        return;
    }
    m_value = value;
    setAccessibleDescription(QString::number(value) + m_unit);
    update();
    emit valueChanged(value);
}

void OptionSlider::setFromPosition(double x) {
    const QRectF t = trackRect();
    const double f = std::clamp((x - t.left()) / t.width(), 0.0, 1.0);
    setValue(int(std::lround(m_min + f * (m_max - m_min))));
}

void OptionSlider::mousePressEvent(QMouseEvent* event) {
    if (event->button() == Qt::LeftButton) {
        setFromPosition(event->position().x());
    }
}

void OptionSlider::mouseMoveEvent(QMouseEvent* event) {
    if (event->buttons() & Qt::LeftButton) {
        setFromPosition(event->position().x());
    }
}

void OptionSlider::wheelEvent(QWheelEvent* event) {
    setValue(m_value + (event->angleDelta().y() > 0 ? 1 : -1) * std::max(1, (m_max - m_min) / 20));
    event->accept();
}

void OptionSlider::keyPressEvent(QKeyEvent* event) {
    switch (event->key()) {
    case Qt::Key_Left:
    case Qt::Key_Down:
        setValue(m_value - 1);
        break;
    case Qt::Key_Right:
    case Qt::Key_Up:
        setValue(m_value + 1);
        break;
    case Qt::Key_PageDown:
        setValue(m_value - 10);
        break;
    case Qt::Key_PageUp:
        setValue(m_value + 10);
        break;
    default:
        QWidget::keyPressEvent(event);
    }
}

void OptionSlider::paintEvent(QPaintEvent* /*event*/) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(Qt::NoPen);
    p.setBrush(Theme::color(underMouse() && isEnabled() ? &ThemeColors::bgControlHover : &ThemeColors::bgControl));
    p.drawRoundedRect(QRectF(rect()), m::controlRadius, m::controlRadius);
    p.setFont(Theme::font(tokens::font::sizeBody));
    p.setPen(Theme::color(&ThemeColors::textSecondary));
    p.drawText(QRectF(10, 0, width(), height()), Qt::AlignVCenter | Qt::AlignLeft, m_label);
    const QRectF t = trackRect();
    const double f = m_max > m_min ? double(m_value - m_min) / (m_max - m_min) : 0.0;
    p.setPen(Qt::NoPen);
    p.setBrush(Theme::color(&ThemeColors::bgControlPressed));
    p.drawRoundedRect(t, 2, 2);
    p.setBrush(Theme::color(&ThemeColors::accent));
    p.drawRoundedRect(QRectF(t.left(), t.top(), t.width() * f, t.height()), 2, 2);
    const QPointF knob(t.left() + t.width() * f, t.center().y());
    p.setBrush(QColor(0, 0, 0, 40));
    p.drawEllipse(knob + QPointF(0, 1), 7, 7);
    p.setBrush(Qt::white);
    p.setPen(QPen(hasFocus() ? Theme::color(&ThemeColors::accent) : Theme::color(&ThemeColors::borderControl), 1));
    p.drawEllipse(knob, 6.5, 6.5);
    p.setFont(Theme::font(tokens::font::sizeBody, tokens::font::weightMedium));
    p.setPen(Theme::color(&ThemeColors::textPrimary));
    p.drawText(QRectF(0, 0, width() - 10, height()), Qt::AlignVCenter | Qt::AlignRight, QString::number(m_value) + m_unit);
}

// --- Switch -----------------------------------------------------------------------------------

Switch::Switch(QWidget* parent) : QAbstractButton(parent) {
    setCheckable(true);
    setCursor(Qt::PointingHandCursor);
    setFocusPolicy(Qt::TabFocus);
    setAttribute(Qt::WA_Hover);
}

void Switch::paintEvent(QPaintEvent* /*event*/) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QRectF r(0, (height() - 20) / 2.0, 36, 20);
    p.setPen(Qt::NoPen);
    const bool hover = underMouse() && isEnabled();
    p.setBrush(isChecked() ? Theme::color(hover ? &ThemeColors::accentHover : &ThemeColors::accent)
                           : hover ? mixColors(Theme::color(&ThemeColors::bgControlPressed),
                                               Theme::color(&ThemeColors::textSecondary), 0.25)
                                   : Theme::color(&ThemeColors::bgControlPressed));
    if (!isEnabled()) {
        p.setOpacity(0.5);
    }
    p.drawRoundedRect(r, 10, 10);
    p.setBrush(Qt::white);
    const QPointF knob = isChecked() ? QPointF(r.right() - 10, r.center().y()) : QPointF(r.left() + 10, r.center().y());
    p.drawEllipse(knob, 7, 7);
}

// --- CaptionLabel / Divider -------------------------------------------------------------------

CaptionLabel::CaptionLabel(const QString& text, QWidget* parent) : QLabel(text, parent) {
    setFont(Theme::captionFont());
    setProperty("role", QStringLiteral("secondary"));
}

Divider::Divider(QWidget* parent) : QWidget(parent) { setFixedSize(13, 16); }

void Divider::paintEvent(QPaintEvent* /*event*/) {
    QPainter p(this);
    p.fillRect(QRect(width() / 2, 0, 1, height()), Theme::color(&ThemeColors::borderSubtle));
}

void paintSwatch(QPainter& p, const QRectF& rect, const QColor& color, qreal radius) {
    p.save();
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(QPen(Theme::color(&ThemeColors::borderSubtle), 0.75));
    p.setBrush(color);
    p.drawRoundedRect(rect, radius, radius);
    p.restore();
}

namespace {

class AccessibleNameFallback : public QObject {
public:
    using QObject::QObject;

    static void apply(QWidget* w) {
        if (!(qobject_cast<QAbstractButton*>(w) || qobject_cast<QAbstractSlider*>(w) ||
              qobject_cast<QAbstractSpinBox*>(w) || qobject_cast<QLineEdit*>(w) || qobject_cast<QComboBox*>(w))) {
            return;
        }
        const QString tip = w->toolTip();
        if (tip.isEmpty() || (!w->accessibleName().isEmpty() && !w->property(kAuto).toBool())) {
            return;
        }
        QString name = tip.section(QStringLiteral(" · "), 0, 0);
        name.remove(u'&');
        w->setAccessibleName(name.trimmed());
        w->setProperty(kAuto, true);
    }

protected:
    bool eventFilter(QObject* watched, QEvent* event) override {
        if (event->type() == QEvent::ToolTipChange || event->type() == QEvent::Polish) {
            if (auto* w = qobject_cast<QWidget*>(watched)) {
                apply(w);
            }
        }
        return false;
    }

private:
    static constexpr const char* kAuto = "zenAccessibleNameFromToolTip";
};

} // namespace

void installAccessibleNameFallback() {
    static AccessibleNameFallback* filter = nullptr;
    if (!filter && qApp) {
        filter = new AccessibleNameFallback(qApp);
        qApp->installEventFilter(filter);
        for (QWidget* w : QApplication::allWidgets()) {
            AccessibleNameFallback::apply(w);
        }
    }
}

} // namespace zen::ui
