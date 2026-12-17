// SPDX-License-Identifier: GPL-3.0-or-later
#include <zen/ui/Widgets.h>

#include <zen/ui/LineIcon.h>
#include <zen/ui/Theme.h>

#include <QAction>
#include <QHBoxLayout>
#include <QPainter>
#include <QPainterPath>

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
            p.setBrush(Theme::color(&ThemeColors::bgSelected));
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
    if (!m_accent && isEnabled() && (m_hover || isDown())) {
        bg = Theme::color(isDown() ? &ThemeColors::bgControlPressed : &ThemeColors::bgControlHover);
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

// --- Switch -----------------------------------------------------------------------------------

Switch::Switch(QWidget* parent) : QAbstractButton(parent) {
    setCheckable(true);
    setCursor(Qt::PointingHandCursor);
    setFocusPolicy(Qt::TabFocus);
}

void Switch::paintEvent(QPaintEvent* /*event*/) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QRectF r(0, (height() - 20) / 2.0, 36, 20);
    p.setPen(Qt::NoPen);
    p.setBrush(Theme::color(isChecked() ? &ThemeColors::accent : &ThemeColors::bgControlPressed));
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

} // namespace zen::ui
