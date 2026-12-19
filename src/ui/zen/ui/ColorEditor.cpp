// SPDX-License-Identifier: GPL-3.0-or-later
#include <zen/ui/ColorEditor.h>

#include <zen/ui/Theme.h>
#include <zen/ui/Tokens.h>
#include <zen/ui/Widgets.h>
#include <zen/ui/Translate.h>

#include <QGridLayout>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QRegularExpressionValidator>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QVBoxLayout>
#include <QWheelEvent>

#include <algorithm>
#include <cmath>
#include <numbers>

namespace zen::ui {

using tokens::ThemeColors;
namespace m = tokens::metrics;

// --- HsvaColor --------------------------------------------------------------------------------

QColor HsvaColor::toColor() const {
    QColor c = QColor::fromHsvF(float(std::fmod(h, 360.0) / 360.0), float(std::clamp(s, 0.0, 1.0)),
                                float(std::clamp(v, 0.0, 1.0)));
    // Normalize to 8 bits per channel: this way colors compare like the pixels in the image.
    const QColor rgb = c.toRgb();
    return QColor(rgb.red(), rgb.green(), rgb.blue(), std::clamp(a, 0, 255));
}

HsvaColor HsvaColor::fromColor(const QColor& color, const HsvaColor& previous) {
    const QColor c = color.toRgb();
    HsvaColor out;
    float hf = 0;
    float sf = 0;
    float vf = 0;
    c.getHsvF(&hf, &sf, &vf);
    out.h = hf < 0 ? previous.h : hf * 360.0;
    // Black, white and grays have no hue: the hue stays, the saturation is 0 (point in the middle of
    // the wheel). Dragging the value slider to 0 and back keeps the saturation, it does not get here.
    out.s = vf <= 0.0f ? 0.0 : sf;
    out.v = vf;
    out.a = c.alpha();
    return out;
}

void paintColorWithChecker(QPainter& p, const QRectF& rect, const QColor& color, qreal radius) {
    if (color.alpha() < 255) {
        QPainterPath clip;
        clip.addRoundedRect(rect, radius, radius);
        p.save();
        p.setClipPath(clip);
        p.fillRect(rect, Theme::color(&ThemeColors::checkerA));
        const int cell = 6;
        for (int y = 0; y * cell < rect.height(); ++y) {
            for (int x = y % 2; x * cell < rect.width(); x += 2) {
                p.fillRect(QRectF(rect.left() + x * cell, rect.top() + y * cell, cell, cell),
                           Theme::color(&ThemeColors::checkerB));
            }
        }
        p.restore();
    }
    paintSwatch(p, rect, color, radius);
}

// --- ColorWheel -------------------------------------------------------------------------------

ColorWheel::ColorWheel(QWidget* parent) : QWidget(parent) {
    setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Preferred);
    setMinimumSize(96, 96);
    setCursor(Qt::CrossCursor);
    setAccessibleName(tx("Color wheel"));
}

void ColorWheel::setColor(const HsvaColor& color) {
    m_color = color;
    update();
}

QRectF ColorWheel::wheelRect() const {
    const double d = std::min(width(), height()) - 4.0;
    return {(width() - d) / 2.0, (height() - d) / 2.0, d, d};
}

void ColorWheel::resizeEvent(QResizeEvent* /*event*/) {
    // Compute the color wheel once per size (angle = hue, radius = saturation).
    const QRectF r = wheelRect();
    const qreal dpr = devicePixelRatioF();
    const int size = int(std::ceil(r.width() * dpr));
    m_wheel = QImage(size, size, QImage::Format_ARGB32_Premultiplied);
    const double c = size / 2.0;
    for (int y = 0; y < size; ++y) {
        auto* line = reinterpret_cast<QRgb*>(m_wheel.scanLine(y));
        for (int x = 0; x < size; ++x) {
            const double dx = x + 0.5 - c;
            const double dy = c - (y + 0.5);
            const double dist = std::hypot(dx, dy) / c;
            double hue = std::atan2(dy, dx) * 180.0 / std::numbers::pi;
            if (hue < 0) {
                hue += 360.0;
            }
            line[x] = QColor::fromHsvF(float(hue / 360.0), float(std::min(dist, 1.0)), 1.0f).rgb();
        }
    }
    m_wheel.setDevicePixelRatio(dpr);
}

void ColorWheel::paintEvent(QPaintEvent* /*event*/) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QRectF r = wheelRect();
    QPainterPath disk;
    disk.addEllipse(r);
    p.save();
    p.setClipPath(disk);
    p.drawImage(r.topLeft(), m_wheel);
    p.restore();
    // Indicating brightness over the wheel would be inaccurate; the wheel shows full brightness as in the design.
    p.setPen(QPen(Theme::color(&ThemeColors::borderSubtle), 1));
    p.setBrush(Qt::NoBrush);
    p.drawEllipse(r);

    const double angle = m_color.h * std::numbers::pi / 180.0;
    const double radius = std::clamp(m_color.s, 0.0, 1.0) * r.width() / 2.0;
    const QPointF marker(r.center().x() + std::cos(angle) * radius, r.center().y() - std::sin(angle) * radius);
    p.setPen(QPen(QColor(0, 0, 0, 90), 3));
    p.drawEllipse(marker, 6, 6);
    p.setPen(QPen(Qt::white, 2));
    p.drawEllipse(marker, 6, 6);
}

void ColorWheel::pickAt(QPointF pos) {
    const QRectF r = wheelRect();
    const double dx = pos.x() - r.center().x();
    const double dy = r.center().y() - pos.y();
    double hue = std::atan2(dy, dx) * 180.0 / std::numbers::pi;
    if (hue < 0) {
        hue += 360.0;
    }
    const double sat = std::min(1.0, std::hypot(dx, dy) / (r.width() / 2.0));
    emit picked(hue, sat);
}

void ColorWheel::mousePressEvent(QMouseEvent* event) {
    if (event->button() == Qt::LeftButton) {
        pickAt(event->position());
    }
}

void ColorWheel::mouseMoveEvent(QMouseEvent* event) {
    if (event->buttons() & Qt::LeftButton) {
        pickAt(event->position());
    }
}

// --- GradientSlider ---------------------------------------------------------------------------

GradientSlider::GradientSlider(Qt::Orientation orientation, int maximum, QWidget* parent)
    : QWidget(parent), m_orientation(orientation), m_max(maximum) {
    setFocusPolicy(Qt::StrongFocus);
    setCursor(Qt::PointingHandCursor);
    if (orientation == Qt::Horizontal) {
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    } else {
        setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Expanding);
    }
}

QSize GradientSlider::sizeHint() const { return m_orientation == Qt::Horizontal ? QSize(140, 18) : QSize(18, 140); }

void GradientSlider::setValue(int value) {
    value = std::clamp(value, 0, m_max);
    if (value != m_value) {
        m_value = value;
        update();
    }
}

void GradientSlider::setStops(const QVector<QColor>& stops) {
    m_stops = stops;
    update();
}

QRectF GradientSlider::trackRect() const {
    constexpr double thickness = 8;
    constexpr double inset = 8; // room for the knob at the ends
    if (m_orientation == Qt::Horizontal) {
        return {inset, (height() - thickness) / 2.0, width() - 2 * inset, thickness};
    }
    return {(width() - thickness) / 2.0, inset, thickness, height() - 2 * inset};
}

void GradientSlider::paintEvent(QPaintEvent* /*event*/) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QRectF t = trackRect();
    const qreal radius = 4;
    if (m_checkered) {
        paintColorWithChecker(p, t, Qt::transparent, radius);
    }
    QLinearGradient g = m_orientation == Qt::Horizontal ? QLinearGradient(t.topLeft(), t.topRight())
                                                        : QLinearGradient(t.bottomLeft(), t.topLeft());
    for (int i = 0; i < m_stops.size(); ++i) {
        g.setColorAt(m_stops.size() == 1 ? 0.0 : double(i) / (m_stops.size() - 1), m_stops[i]);
    }
    p.setPen(Qt::NoPen);
    p.setBrush(g);
    p.drawRoundedRect(t, radius, radius);

    const double f = m_max > 0 ? double(m_value) / m_max : 0.0;
    const QPointF knob = m_orientation == Qt::Horizontal ? QPointF(t.left() + f * t.width(), t.center().y())
                                                         : QPointF(t.center().x(), t.bottom() - f * t.height());
    p.setBrush(QColor(0, 0, 0, 50));
    p.drawEllipse(knob + QPointF(0, 1), 7.5, 7.5);
    p.setBrush(Qt::white);
    p.setPen(QPen(hasFocus() ? Theme::color(&ThemeColors::accent) : Theme::color(&ThemeColors::borderControl), 1));
    p.drawEllipse(knob, 7, 7);
}

void GradientSlider::edit(int value) {
    value = std::clamp(value, 0, m_max);
    if (value != m_value) {
        m_value = value;
        update();
        emit valueEdited(value);
    }
}

void GradientSlider::setFromPosition(QPointF pos) {
    const QRectF t = trackRect();
    const double f = m_orientation == Qt::Horizontal ? (pos.x() - t.left()) / t.width()
                                                     : (t.bottom() - pos.y()) / t.height();
    edit(int(std::lround(std::clamp(f, 0.0, 1.0) * m_max)));
}

void GradientSlider::mousePressEvent(QMouseEvent* event) {
    if (event->button() == Qt::LeftButton) {
        setFromPosition(event->position());
    }
}

void GradientSlider::mouseMoveEvent(QMouseEvent* event) {
    if (event->buttons() & Qt::LeftButton) {
        setFromPosition(event->position());
    }
}

void GradientSlider::wheelEvent(QWheelEvent* event) {
    edit(m_value + (event->angleDelta().y() > 0 ? 1 : -1));
    event->accept();
}

void GradientSlider::keyPressEvent(QKeyEvent* event) {
    const int page = std::max(1, m_max / 10);
    switch (event->key()) {
    case Qt::Key_Left:
    case Qt::Key_Down:
        edit(m_value - 1);
        break;
    case Qt::Key_Right:
    case Qt::Key_Up:
        edit(m_value + 1);
        break;
    case Qt::Key_PageDown:
        edit(m_value - page);
        break;
    case Qt::Key_PageUp:
        edit(m_value + page);
        break;
    case Qt::Key_Home:
        edit(0);
        break;
    case Qt::Key_End:
        edit(m_max);
        break;
    default:
        QWidget::keyPressEvent(event);
    }
}

// --- ColorEditor ------------------------------------------------------------------------------

ColorEditor::ColorEditor(QWidget* parent)
    : QObject(parent), m_wheelPart(new QWidget(parent)), m_sliderPart(new QWidget(parent)),
      m_wheel(new ColorWheel(m_wheelPart)), m_valueBar(new GradientSlider(Qt::Vertical, 100, m_wheelPart)),
      m_alphaBar(new GradientSlider(Qt::Vertical, 255, m_wheelPart)), m_hex(new QLineEdit(m_sliderPart)) {
    auto* wheelLayout = new QHBoxLayout(m_wheelPart);
    wheelLayout->setContentsMargins(0, 0, 0, 0);
    wheelLayout->setSpacing(8);
    wheelLayout->addWidget(m_wheel, 1);
    wheelLayout->addWidget(m_valueBar);
    wheelLayout->addWidget(m_alphaBar);
    m_alphaBar->setCheckered(true);
    m_alphaBar->setAccessibleName(tx("Transparency"));
    m_alphaBar->setToolTip(tx("Transparency"));
    m_alphaBar->hide();
    connect(m_alphaBar, &GradientSlider::valueEdited, this, [this](int v) { editChannel(A, v); });
    m_valueBar->setAccessibleName(tx("Brightness"));
    connect(m_wheel, &ColorWheel::picked, this, [this](double h, double s) {
        HsvaColor c = m_color;
        c.h = h;
        c.s = s;
        if (c.v <= 0.0) {
            c.v = 1.0; // picking in the color wheel should visibly do something when black
        }
        apply(c, true, nullptr);
    });
    connect(m_valueBar, &GradientSlider::valueEdited, this, [this](int v) { editChannel(V, v); });

    auto* grid = new QGridLayout(m_sliderPart);
    grid->setContentsMargins(0, 0, 0, 0);
    grid->setHorizontalSpacing(8);
    grid->setVerticalSpacing(4);
    grid->setColumnStretch(1, 1);
    int row = 0;
    auto caption = [&](const QString& text) {
        auto* label = new CaptionLabel(text, m_sliderPart);
        if (row > 0) {
            label->setContentsMargins(0, 8, 0, 0); // spacing before each section
        }
        grid->addWidget(label, row, 0, 1, 2, Qt::AlignLeft | Qt::AlignVCenter);
        return label;
    };

    caption(tx("Hex"));
    m_hex->setAccessibleName(tx("Hexadecimal value"));
    m_hex->setValidator(new QRegularExpressionValidator(QRegularExpression(QStringLiteral("#?[0-9A-Fa-f]{0,8}")), m_hex));
    m_hex->setFixedWidth(96);
    m_hex->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    grid->addWidget(m_hex, row++, 2, Qt::AlignRight);
    connect(m_hex, &QLineEdit::textEdited, this, [this](QString text) {
        text.remove(u'#');
        if (text.size() != 6 && text.size() != 8) {
            return;
        }
        bool ok = false;
        const uint value = text.toUInt(&ok, 16);
        if (!ok) {
            return;
        }
        QColor c = QColor::fromRgb(value & 0xFFFFFF);
        c.setAlpha(text.size() == 8 ? int(value >> 24) : m_color.a);
        m_exact = c;
        apply(HsvaColor::fromColor(c, m_color), true, m_hex, true);
    });
    connect(m_hex, &QLineEdit::editingFinished, this, [this] { refresh(nullptr); });

    struct Spec {
        Channel channel;
        const char* label;
        const char* name;
        int max;
    };
    const Spec specs[] = {{R, "R", "Red", 255},        {G, "G", "Green", 255},          {B, "B", "Blue", 255},
                          {H, "H", "Hue", 360},   {S, "S", "Saturation", 100},     {V, "V", "Brightness", 100},
                          {A, "A", "Opacity", 255}};
    for (const Spec& spec : specs) {
        if (spec.channel == R) {
            caption(tx("RGB"));
            ++row;
        } else if (spec.channel == H) {
            caption(tx("HSV"));
            ++row;
        } else if (spec.channel == A) {
            caption(tx("Transparency"));
            ++row;
        }
        auto* label = new QLabel(QString::fromLatin1(spec.label), m_sliderPart);
        label->setProperty("role", QStringLiteral("secondary"));
        label->setFixedWidth(12);
        auto* slider = new GradientSlider(Qt::Horizontal, spec.max, m_sliderPart);
        slider->setAccessibleName(tx(spec.name, "color"));
        slider->setCheckered(spec.channel == A);
        auto* spin = new QSpinBox(m_sliderPart);
        spin->setRange(0, spec.max);
        spin->setButtonSymbols(QAbstractSpinBox::NoButtons);
        spin->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
        spin->setFixedWidth(56);
        spin->setAccessibleName(tx(spec.name, "color"));
        grid->addWidget(label, row, 0);
        grid->addWidget(slider, row, 1);
        grid->addWidget(spin, row, 2, Qt::AlignRight);
        ++row;
        m_sliders[spec.channel] = slider;
        m_spins[spec.channel] = spin;
        const Channel ch = spec.channel;
        connect(slider, &GradientSlider::valueEdited, this, [this, ch](int v) { editChannel(ch, v); });
        connect(spin, &QSpinBox::valueChanged, this, [this, ch](int v) {
            if (!m_updating) {
                editChannel(ch, v);
            }
        });
    }
    grid->setRowStretch(row, 1);
    m_exact = QColor(0, 0, 0);
    apply(HsvaColor::fromColor(Qt::black), false, nullptr, true);
}

void ColorEditor::setColor(const QColor& color) {
    const QColor rgb = color.toRgb();
    const QColor exact(rgb.red(), rgb.green(), rgb.blue(), rgb.alpha());
    if (exact == m_exact) {
        return;
    }
    m_exact = exact;
    apply(HsvaColor::fromColor(exact, m_color), false, nullptr, true);
}

void ColorEditor::editChannel(Channel channel, int value) {
    HsvaColor c = m_color;
    if (channel <= B) {
        QColor rgb = m_exact; // starting from the exact color, not rounded via HSV
        if (channel == R) {
            rgb.setRed(value);
        } else if (channel == G) {
            rgb.setGreen(value);
        } else {
            rgb.setBlue(value);
        }
        m_exact = rgb;
        apply(HsvaColor::fromColor(rgb, m_color), true, m_spins[channel], true);
        return;
    } else if (channel == H) {
        c.h = value % 360;
    } else if (channel == S) {
        c.s = value / 100.0;
    } else if (channel == V) {
        c.v = value / 100.0;
    } else {
        c.a = value;
        m_exact.setAlpha(value); // opacity only: RGB stays exact
        apply(c, true, m_spins[channel], true);
        return;
    }
    apply(c, true, m_spins[channel]);
}

void ColorEditor::apply(const HsvaColor& color, bool fromUser, const QWidget* source, bool exactSet) {
    m_color = color;
    if (!exactSet) {
        m_exact = m_color.toColor(); // editing via HSV or color wheel
    }
    refresh(source);
    if (fromUser) {
        emit colorEdited(m_exact);
    }
}

void ColorEditor::refresh(const QWidget* source) {
    const QColor c = m_exact;
    const bool wasUpdating = m_updating;
    m_updating = true;
    m_wheel->setColor(m_color);
    m_valueBar->setValue(int(std::lround(m_color.v * 100)));
    m_valueBar->setStops({Qt::black, HsvaColor{m_color.h, m_color.s, 1.0, 255}.toColor()});
    if (source != m_hex) {
        const QString hex = c.alpha() < 255 ? QStringLiteral("%1%2").arg(c.alpha(), 2, 16, QLatin1Char('0')).arg(c.name().mid(1))
                                            : c.name().mid(1);
        m_hex->setText(QStringLiteral("#") + hex.toUpper());
    }
    const int values[ChannelCount] = {c.red(),
                                      c.green(),
                                      c.blue(),
                                      int(std::lround(m_color.h)) % 360,
                                      int(std::lround(m_color.s * 100)),
                                      int(std::lround(m_color.v * 100)),
                                      c.alpha()};
    for (int ch = 0; ch < ChannelCount; ++ch) {
        m_sliders[ch]->setValue(values[ch]);
        if (m_spins[ch] != source) {
            const QSignalBlocker block(m_spins[ch]);
            m_spins[ch]->setValue(values[ch]);
        }
    }
    auto withRgb = [&](int r, int g, int b) { return QColor(r, g, b); };
    m_sliders[R]->setStops({withRgb(0, c.green(), c.blue()), withRgb(255, c.green(), c.blue())});
    m_sliders[G]->setStops({withRgb(c.red(), 0, c.blue()), withRgb(c.red(), 255, c.blue())});
    m_sliders[B]->setStops({withRgb(c.red(), c.green(), 0), withRgb(c.red(), c.green(), 255)});
    QVector<QColor> hues;
    for (int i = 0; i <= 6; ++i) {
        hues.push_back(HsvaColor{i * 60.0, std::max(m_color.s, 0.15), std::max(m_color.v, 0.35), 255}.toColor());
    }
    m_sliders[H]->setStops(hues);
    m_sliders[S]->setStops({HsvaColor{m_color.h, 0, m_color.v, 255}.toColor(),
                            HsvaColor{m_color.h, 1, m_color.v, 255}.toColor()});
    m_sliders[V]->setStops({Qt::black, HsvaColor{m_color.h, m_color.s, 1, 255}.toColor()});
    QColor transparent = c;
    transparent.setAlpha(0);
    QColor opaque = c;
    opaque.setAlpha(255);
    m_sliders[A]->setStops({transparent, opaque});
    m_alphaBar->setValue(c.alpha());
    m_alphaBar->setStops({transparent, opaque});
    m_updating = wasUpdating;
}

void ColorEditor::setAlphaBarVisible(bool visible) { m_alphaBar->setVisible(visible); }

// --- PaletteGrid ------------------------------------------------------------------------------

namespace {
constexpr int kColumns = 16;
}

PaletteGrid::PaletteGrid(QWidget* parent) : QWidget(parent) {
    setMouseTracking(true);
    setAccessibleName(tx("Palette"));
}

void PaletteGrid::setColors(const QVector<QColor>& colors) {
    m_colors = colors;
    updateGeometry();
    update();
}

void PaletteGrid::setVisibleRows(int rows) {
    m_visibleRows = std::max(0, rows);
    updateGeometry();
    update();
}

int PaletteGrid::shownCount() const {
    const auto all = int(m_colors.size());
    return m_visibleRows > 0 ? std::min(all, m_visibleRows * kColumns) : all;
}

QSize PaletteGrid::sizeHint() const {
    const int step = m::paletteSwatch + m::paletteGap;
    const int rows = std::max(1, (shownCount() + kColumns - 1) / kColumns);
    return {kColumns * step - m::paletteGap, int(rows) * step - m::paletteGap};
}

int PaletteGrid::indexAt(QPointF pos) const {
    const int step = m::paletteSwatch + m::paletteGap;
    if (pos.x() < 0 || pos.y() < 0) {
        return -1;
    }
    const int col = int(pos.x()) / step;
    const int index = (int(pos.y()) / step) * kColumns + col;
    return (col < kColumns && index < shownCount()) ? index : -1;
}

void PaletteGrid::paintEvent(QPaintEvent* /*event*/) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const int step = m::paletteSwatch + m::paletteGap;
    for (int i = 0; i < shownCount(); ++i) {
        const QRectF r((i % kColumns) * step, (i / kColumns) * step, m::paletteSwatch, m::paletteSwatch);
        paintColorWithChecker(p, r, m_colors[i], 3);
    }
}

void PaletteGrid::mouseMoveEvent(QMouseEvent* event) {
    const int index = indexAt(event->position());
    setCursor(index >= 0 ? Qt::PointingHandCursor : Qt::ArrowCursor);
    setToolTip(index >= 0 ? m_colors[index].name(m_colors[index].alpha() < 255 ? QColor::HexArgb : QColor::HexRgb)
                                .toUpper()
                          : QString());
}

void PaletteGrid::mousePressEvent(QMouseEvent* event) {
    if (const int index = indexAt(event->position()); index >= 0) {
        emit colorClicked(index, event->button(), event->modifiers());
    }
}

} // namespace zen::ui
