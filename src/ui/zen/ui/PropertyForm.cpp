// SPDX-License-Identifier: GPL-3.0-or-later
#include <zen/ui/PropertyForm.h>

#include <zen/ui/Dialogs.h>
#include <zen/ui/FieldWidgets.h>
#include <zen/ui/LineIcon.h>
#include <zen/ui/Theme.h>
#include <zen/ui/Widgets.h>

#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QGuiApplication>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QRandomGenerator>
#include <QTabWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <numbers>

namespace zen::ui {

using core::Property;
using core::PropertyKind;

QLabel* fieldCaption(const QString& text, QWidget* parent) {
    auto* l = new QLabel(text, parent);
    l->setProperty("role", QStringLiteral("secondary"));
    return l;
}

namespace {

QColor toQColor(core::ColorBgra c) { return QColor(c.r, c.g, c.b, c.a); }
core::ColorBgra toBgra(const QColor& c) {
    return core::ColorBgra::fromRgba(std::uint8_t(c.red()), std::uint8_t(c.green()), std::uint8_t(c.blue()),
                                     std::uint8_t(c.alpha()));
}

/// Angle wheel: dragging sets the angle (0° = right, counterclockwise positive).
class AngleWheel : public QWidget {
public:
    explicit AngleWheel(QWidget* parent) : QWidget(parent) {
        setFixedSize(64, 64);
        setCursor(Qt::CrossCursor);
    }
    std::function<void(double)> onDragged;
    void setAngle(double a) {
        m_angle = a;
        update();
    }

protected:
    void paintEvent(QPaintEvent* /*event*/) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        const QRectF r = QRectF(rect()).adjusted(2, 2, -2, -2);
        p.setPen(QPen(Theme::color(&ThemeColors::borderControl), 1));
        p.setBrush(Theme::color(&ThemeColors::bgControl));
        p.drawEllipse(r);
        const QPointF c = r.center();
        const double rad = m_angle * std::numbers::pi / 180;
        const QPointF tip(c.x() + std::cos(rad) * r.width() / 2, c.y() - std::sin(rad) * r.height() / 2);
        p.setPen(QPen(Theme::color(&ThemeColors::accent), 2, Qt::SolidLine, Qt::RoundCap));
        p.drawLine(c, tip);
        p.setBrush(Theme::color(&ThemeColors::accent));
        p.drawEllipse(c, 2.5, 2.5);
    }
    void mousePressEvent(QMouseEvent* e) override { drag(e->position()); }
    void mouseMoveEvent(QMouseEvent* e) override {
        if (e->buttons() & Qt::LeftButton) {
            drag(e->position());
        }
    }

private:
    void drag(QPointF pos) {
        const QPointF d = pos - QRectF(rect()).center();
        double a = std::atan2(-d.y(), d.x()) * 180 / std::numbers::pi;
        if (QGuiApplication::keyboardModifiers() & Qt::ShiftModifier) {
            a = std::round(a / 15) * 15;
        }
        if (onDragged) {
            onDragged(a);
        }
    }
    double m_angle = 0;
};

/// Color field: shows the color, click opens the color dialog.
class ColorSwatch : public QAbstractButton {
public:
    explicit ColorSwatch(QWidget* parent) : QAbstractButton(parent) {
        setFixedSize(64, 28);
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
        const QRectF r = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);
        QPainterPath path;
        path.addRoundedRect(r, 6, 6);
        p.setClipPath(path);
        // Checkerboard for transparency
        for (int y = 0; y < height(); y += 6) {
            for (int x = 0; x < width(); x += 6) {
                p.fillRect(x, y, 6, 6, ((x + y) / 6) % 2 ? QColor(200, 200, 200) : QColor(255, 255, 255));
            }
        }
        p.fillRect(r, m_color);
        p.setClipping(false);
        p.setPen(QPen(Theme::color(&ThemeColors::borderControl), 1));
        p.setBrush(Qt::NoBrush);
        p.drawPath(path);
    }

private:
    QColor m_color;
};

QString gradientCss(core::SliderStyle style) {
    QString stops;
    switch (style) {
    case core::SliderStyle::Hue:
        stops = QStringLiteral("stop:0 #00ffff, stop:0.167 #0000ff, stop:0.333 #ff00ff, stop:0.5 #ff0000, "
                               "stop:0.667 #ffff00, stop:0.833 #00ff00, stop:1 #00ffff");
        break;
    case core::SliderStyle::Saturation:
        stops = QStringLiteral("stop:0 #808080, stop:1 #ff3030");
        break;
    case core::SliderStyle::Lightness:
        stops = QStringLiteral("stop:0 #000000, stop:0.5 #808080, stop:1 #ffffff");
        break;
    case core::SliderStyle::Temperature:
        stops = QStringLiteral("stop:0 #4f8cff, stop:0.5 #e8e8e8, stop:1 #ff9a3c");
        break;
    case core::SliderStyle::Tint:
        stops = QStringLiteral("stop:0 #e040e0, stop:0.5 #e8e8e8, stop:1 #40c040");
        break;
    default:
        return {};
    }
    return QStringLiteral("QSlider::groove:horizontal { height: 6px; border-radius: 3px; background: "
                          "qlineargradient(x1:0, y1:0, x2:1, y2:0, %1); }"
                          "QSlider::sub-page:horizontal, QSlider::add-page:horizontal { background: transparent; }"
                          "QSlider::handle:horizontal { width: 14px; margin: -5px 0; border-radius: 7px; "
                          "background: white; border: 1px solid #888; }")
        .arg(stops);
}

} // namespace

PropertyForm::PropertyForm(core::PropertySchema schema, core::PropertyValues values, QImage thumbnail, QWidget* parent)
    : QWidget(parent), m_schema(std::move(schema)), m_values(core::PropertyValues::merged(m_schema, values)),
      m_thumbnail(std::move(thumbnail)) {
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(10);
    build();
}

void PropertyForm::build() {
    auto* m_layout = static_cast<QVBoxLayout*>(layout());
    // Tabs only if the schema names some
    std::vector<QString> tabs;
    for (const Property& p : m_schema) {
        const QString t = QString::fromStdString(p.tab);
        if (!t.isEmpty() && std::find(tabs.begin(), tabs.end(), t) == tabs.end()) {
            tabs.push_back(t);
        }
    }
    QTabWidget* tabWidget = nullptr;
    QHash<QString, QVBoxLayout*> pages;
    if (!tabs.empty()) {
        tabWidget = new QTabWidget(this);
        for (const QString& t : tabs) {
            auto* page = new QWidget(tabWidget);
            auto* l = new QVBoxLayout(page);
            l->setContentsMargins(8, 12, 8, 8);
            l->setSpacing(10);
            pages.insert(t, l);
            tabWidget->addTab(page, t);
        }
        m_layout->addWidget(tabWidget);
    }
    for (const Property& p : m_schema) {
        QVBoxLayout* target = pages.value(QString::fromStdString(p.tab), m_layout);
        QWidget* parent = target->parentWidget() ? target->parentWidget() : this;
        if (!tabs.empty() && p.tab.empty()) {
            target = m_layout;
            parent = this;
        }
        QWidget* w = createField(p, parent);
        target->addWidget(w);
        m_fields.insert(QString::fromStdString(p.id), w);
    }
    for (auto* l : pages) {
        l->addStretch(1);
    }
    updateEnabled();
}

void PropertyForm::resetToDefaults() {
    // Rebuild the fields: simpler and safer than resetting each field individually
    auto* l = static_cast<QVBoxLayout*>(layout());
    while (QLayoutItem* item = l->takeAt(0)) {
        if (QWidget* w = item->widget()) {
            w->hide();
            w->deleteLater();
        }
        delete item;
    }
    m_setters.clear();
    m_fields.clear();
    m_values = core::PropertyValues::defaults(m_schema);
    build();
    emit changed();
}

void PropertyForm::setNumber(const QString& id, double value) {
    if (auto setter = m_setters.value(id)) {
        setter(value);
    } else {
        m_values.setNumber(id.toStdString(), value);
        emitChanged();
    }
}

void PropertyForm::updateEnabled() {
    for (const Property& p : m_schema) {
        if (p.enabledBy.empty()) {
            continue;
        }
        if (QWidget* field = m_fields.value(QString::fromStdString(p.id))) {
            field->setEnabled(m_values.isEnabled(p));
        }
    }
}

void PropertyForm::emitChanged() {
    updateEnabled();
    emit changed();
}

QWidget* PropertyForm::createField(const Property& p, QWidget* parent) {
    const QString id = QString::fromStdString(p.id);
    const QString label = QString::fromStdString(p.label);
    auto* box = new QWidget(parent);
    auto* col = new QVBoxLayout(box);
    col->setContentsMargins(0, 0, 0, 0);
    col->setSpacing(4);

    switch (p.kind) {
    case PropertyKind::Int:
    case PropertyKind::Double: {
        // Fields behind a checkbox carry its label (Posterize)
        if (!label.isEmpty() && (p.enabledBy.empty() || !p.enabledValues.empty())) {
            col->addWidget(fieldCaption(label, box));
        }
        const int decimals = p.kind == PropertyKind::Int ? 0 : p.decimals;
        auto* f = new SliderField(label, p.minimum, p.maximum, p.defaultValue, decimals, p.logarithmic && p.minimum > 0,
                                  box);
        f->field()->setObjectName(id);
        if (const QString css = gradientCss(p.style); !css.isEmpty()) {
            f->slider()->setStyleSheet(css);
        }
        f->setValue(m_values.number(p.id));
        f->onChanged = [this, id, p](double v) {
            m_values.setNumber(p.id, v);
            // Posterize "Linked": keep the coupled level sliders in sync
            if (!m_linking && !p.enabledBy.empty() && m_values.flag("linked")) {
                m_linking = true;
                for (const Property& other : m_schema) {
                    if (other.id != p.id && !other.enabledBy.empty() && other.kind == p.kind) {
                        if (auto setter = m_setters.value(QString::fromStdString(other.id))) {
                            setter(v);
                        }
                    }
                }
                m_linking = false;
            }
            emitChanged();
        };
        m_setters.insert(id, [f](double v) { f->setValue(v); });
        col->addWidget(f);
        break;
    }
    case PropertyKind::Angle: {
        col->addWidget(fieldCaption(label, box));
        auto* row = new QHBoxLayout;
        row->setSpacing(8);
        auto* wheel = new AngleWheel(box);
        auto* spin = new QDoubleSpinBox(box);
        spin->setObjectName(id);
        spin->setRange(p.minimum, p.maximum);
        spin->setDecimals(p.decimals);
        spin->setFixedWidth(90);
        spin->setAccessibleName(label);
        auto* reset = new IconButton(QStringLiteral("reset"), IconButton::Variant::Ghost, box);
        reset->setButtonSize(26);
        reset->setIconSize(14);
        reset->setToolTip(QStringLiteral("Reset"));
        row->addStretch(1);
        row->addWidget(wheel);
        row->addStretch(1);
        row->addWidget(spin, 0, Qt::AlignTop);
        row->addWidget(reset, 0, Qt::AlignTop);
        col->addLayout(row);
        auto set = [this, spin, wheel, p](double v) {
            v = std::remainder(v, 360.0);
            v = std::clamp(v, p.minimum, p.maximum);
            wheel->setAngle(v);
            if (std::abs(spin->value() - v) > 1e-9) {
                spin->setValue(v);
            }
            m_values.setNumber(p.id, v);
        };
        set(m_values.number(p.id));
        wheel->onDragged = [set, this](double a) {
            set(a);
            emitChanged();
        };
        connect(spin, &QDoubleSpinBox::valueChanged, this, [set, this](double v) {
            set(v);
            emitChanged();
        });
        connect(reset, &QAbstractButton::clicked, this, [set, this, p] {
            set(p.defaultValue);
            emitChanged();
        });
        m_setters.insert(id, [set, this](double v) {
            set(v);
            emitChanged();
        });
        break;
    }
    case PropertyKind::Pan: {
        col->addWidget(fieldCaption(label, box));
        auto* row = new QHBoxLayout;
        row->setSpacing(10);
        const QImage thumb = m_thumbnail.isNull()
                                 ? QImage(148, 148, QImage::Format_ARGB32)
                                 : m_thumbnail.scaled(148, 148, Qt::KeepAspectRatio, Qt::SmoothTransformation);
        auto* pad = new PanPad(thumb, box, 1.0);
        auto* fields = new QVBoxLayout;
        auto* fx = new SliderField(label + QStringLiteral(" X"), -2, 2, p.defaultPoint.x, 2, false, box);
        auto* fy = new SliderField(label + QStringLiteral(" Y"), -2, 2, p.defaultPoint.y, 2, false, box);
        fx->field()->setObjectName(id + QStringLiteral(".x"));
        fy->field()->setObjectName(id + QStringLiteral(".y"));
        fields->addWidget(fx);
        fields->addWidget(fy);
        row->addWidget(pad);
        row->addLayout(fields, 1);
        col->addLayout(row);
        const core::PointF start = m_values.point(p.id);
        fx->setValue(start.x);
        fy->setValue(start.y);
        pad->setPan(start.x, start.y);
        auto update = [this, fx, fy, pad, p] {
            m_values.setPoint(p.id, {fx->value(), fy->value()});
            pad->setPan(fx->value(), fy->value());
            emitChanged();
        };
        fx->onChanged = [update](double) { update(); };
        fy->onChanged = [update](double) { update(); };
        pad->onDragged = [fx, fy](double x, double y) {
            fx->setValue(x);
            fy->setValue(y);
        };
        break;
    }
    case PropertyKind::Choice: {
        auto* row = new QHBoxLayout;
        row->setSpacing(8);
        auto* combo = new QComboBox(box);
        combo->setObjectName(id);
        combo->setAccessibleName(label);
        for (const std::string& c : p.choices) {
            combo->addItem(QString::fromStdString(c));
        }
        combo->setCurrentIndex(m_values.choice(p.id));
        if (!label.isEmpty()) {
            col->addWidget(fieldCaption(label, box));
        }
        combo->setSizeAdjustPolicy(QComboBox::AdjustToContents);
        row->addWidget(combo);
        row->addStretch(1);
        col->addLayout(row);
        connect(combo, &QComboBox::currentIndexChanged, this, [this, p](int i) {
            m_values.setNumber(p.id, i);
            emitChanged();
        });
        m_setters.insert(id, [combo](double v) { combo->setCurrentIndex(int(v)); });
        break;
    }
    case PropertyKind::Bool: {
        auto* check = new QCheckBox(label, box);
        check->setObjectName(id);
        check->setChecked(m_values.flag(p.id));
        col->addWidget(check);
        connect(check, &QCheckBox::toggled, this, [this, p](bool on) {
            m_values.setNumber(p.id, on ? 1 : 0);
            emitChanged();
        });
        m_setters.insert(id, [check](double v) { check->setChecked(v != 0); });
        // The checkbox itself is the field (for enabledBy)
        m_fields.insert(id, check);
        return check;
    }
    case PropertyKind::Color: {
        col->addWidget(fieldCaption(label, box));
        auto* row = new QHBoxLayout;
        auto* swatch = new ColorSwatch(box);
        swatch->setObjectName(id);
        swatch->setToolTip(label);
        swatch->setColor(toQColor(m_values.color(p.id)));
        auto* reset = new IconButton(QStringLiteral("reset"), IconButton::Variant::Ghost, box);
        reset->setButtonSize(26);
        reset->setIconSize(14);
        reset->setToolTip(QStringLiteral("Reset"));
        row->addWidget(swatch);
        row->addStretch(1);
        row->addWidget(reset);
        col->addLayout(row);
        connect(swatch, &QAbstractButton::clicked, this, [this, swatch, p, label] {
            ColorDialog dlg(label, swatch->color(), {}, this);
            if (dlg.exec() == QDialog::Accepted) {
                QColor c = dlg.color();
                if (!p.colorAlpha) {
                    c.setAlpha(255);
                }
                swatch->setColor(c);
                m_values.setColor(p.id, toBgra(c));
                emitChanged();
            }
        });
        connect(reset, &QAbstractButton::clicked, this, [this, swatch, p] {
            swatch->setColor(toQColor(p.defaultColor));
            m_values.setColor(p.id, p.defaultColor);
            emitChanged();
        });
        break;
    }
    case PropertyKind::Seed: {
        auto* button = new QPushButton(QString::fromStdString(p.buttonText), box);
        button->setObjectName(id);
        auto* row = new QHBoxLayout;
        row->addWidget(button);
        row->addStretch(1);
        col->addLayout(row);
        connect(button, &QPushButton::clicked, this, [this, p] {
            m_values.setNumber(p.id, double(QRandomGenerator::global()->bounded(0x7fffffff)));
            emitChanged();
        });
        break;
    }
    case PropertyKind::Note: {
        auto* note = new QLabel(label, box);
        note->setWordWrap(true);
        note->setProperty("role", QStringLiteral("secondary"));
        col->addWidget(note);
        break;
    }
    }
    return box;
}

} // namespace zen::ui
