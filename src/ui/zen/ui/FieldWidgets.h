// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// Input fields of the generated dialogs (Rotate / Zoom, effects): slider with number field and
// "Reset", field for center/offset.

#include <zen/ui/LineIcon.h>
#include <zen/ui/Theme.h>
#include <zen/ui/Widgets.h>
#include <zen/ui/Translate.h>

#include <QDoubleSpinBox>
#include <QHBoxLayout>
#include <QImage>
#include <QMouseEvent>
#include <QPainter>
#include <QSlider>
#include <QWidget>

#include <algorithm>
#include <cmath>
#include <functional>
#include <limits>

namespace zen::ui {

using tokens::ThemeColors;

/// Slider + number field + "Reset" (as in the effect dialogs of the original).
class SliderField : public QWidget {
public:
    SliderField(const QString& name, double min, double max, double reset, int decimals, bool logarithmic,
                QWidget* parent)
        : QWidget(parent), m_min(min), m_max(max), m_reset(reset), m_log(logarithmic), m_decimals(decimals),
          m_slider(new QSlider(Qt::Horizontal, this)), m_field(new QDoubleSpinBox(this)),
          m_resetButton(new IconButton(QStringLiteral("reset"), IconButton::Variant::Ghost, this)) {
        auto* row = new QHBoxLayout(this);
        row->setContentsMargins(0, 0, 0, 0);
        row->setSpacing(8);
        // The slider moves in exactly the steps the number field shows (e.g. 0.01 with two
        // decimals); logarithmic sliders keep a fine scale and round to the shown decimals.
        const double unit = std::pow(10.0, -decimals);
        m_steps = logarithmic ? kLogSteps
                              : int(std::clamp(std::lround((max - min) / unit), 1L, long(kMaxSteps)));
        m_slider->setRange(0, m_steps);
        m_slider->setSingleStep(1);
        m_slider->setPageStep(std::max(1, m_steps / 10));
        m_slider->setAccessibleName(name);
        m_field->setRange(min, max);
        m_field->setDecimals(decimals);
        // Arrow keys: about 1 % of the range, never finer than the shown decimals
        m_field->setSingleStep(std::max(unit, std::pow(10.0, std::floor(std::log10((max - min) / 100.0)))));
        m_field->setFixedWidth(90);
        m_field->setAccessibleName(name);
        m_resetButton->setButtonSize(26);
        m_resetButton->setIconSize(14);
        m_resetButton->setToolTip(tx("Reset"));
        row->addWidget(m_slider, 1);
        row->addWidget(m_field);
        row->addWidget(m_resetButton);
        connect(m_slider, &QSlider::valueChanged, this, [this](int v) {
            if (!m_syncing) {
                setValue(fromSlider(v));
            }
        });
        connect(m_field, &QDoubleSpinBox::valueChanged, this, [this](double v) { setValue(v); });
        connect(m_resetButton, &QAbstractButton::clicked, this, [this] { setValue(m_reset); });
        setValue(reset);
    }

    std::function<void(double)> onChanged;

    [[nodiscard]] double value() const { return m_field->value(); }
    [[nodiscard]] QDoubleSpinBox* field() const { return m_field; }
    [[nodiscard]] QSlider* slider() const { return m_slider; }

    void setValue(double v) {
        v = std::clamp(rounded(v), m_min, m_max);
        const bool changed = std::abs(v - m_value) > 1e-12;
        m_value = v;
        m_syncing = true;
        m_field->setValue(v);
        m_slider->setValue(toSlider(v));
        m_syncing = false;
        if (changed && onChanged) {
            onChanged(m_field->value());
        }
    }

private:
    static constexpr int kLogSteps = 1000;
    static constexpr int kMaxSteps = 1'000'000;
    [[nodiscard]] double rounded(double v) const {
        const double scale = std::pow(10.0, m_decimals);
        return std::round(v * scale) / scale;
    }
    [[nodiscard]] int toSlider(double v) const {
        const double t = m_log ? (std::log(v) - std::log(m_min)) / (std::log(m_max) - std::log(m_min))
                               : (v - m_min) / (m_max - m_min);
        return int(std::lround(t * m_steps));
    }
    [[nodiscard]] double fromSlider(int s) const {
        const double t = double(s) / m_steps;
        return rounded(m_log ? std::exp(std::log(m_min) + t * (std::log(m_max) - std::log(m_min)))
                             : m_min + t * (m_max - m_min));
    }

    double m_min, m_max, m_reset;
    bool m_log;
    int m_decimals;
    int m_steps = 1;
    double m_value = std::numeric_limits<double>::quiet_NaN();
    bool m_syncing = false;
    QSlider* m_slider;
    QDoubleSpinBox* m_field;
    IconButton* m_resetButton;
};

/// Field for the offset: thumbnail, dragging sets the center.
class PanPad : public QWidget {
public:
    PanPad(const QImage& thumbnail, QWidget* parent, double range = 10)
        : QWidget(parent), m_thumb(thumbnail), m_range(range) {
        const QSize s = thumbnail.size().scaled(74, 74, Qt::KeepAspectRatio).expandedTo(QSize(8, 8));
        setFixedSize(s + QSize(2, 2));
        setCursor(Qt::CrossCursor);
        setToolTip(tx("Drag to move"));
    }
    std::function<void(double, double)> onDragged;
    void setPan(double x, double y) {
        m_x = x;
        m_y = y;
        update();
    }

protected:
    void paintEvent(QPaintEvent* /*event*/) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        const QRectF r = QRectF(rect()).adjusted(1, 1, -1, -1);
        p.fillRect(r, Theme::color(&ThemeColors::bgControl));
        p.drawImage(r, m_thumb);
        p.setPen(QPen(Theme::color(&ThemeColors::borderControl), 1));
        p.setBrush(Qt::NoBrush);
        p.drawRect(r);
        const QPointF c = r.center();
        const QPointF target(c.x() + m_x / m_range * r.width() / 2, c.y() + m_y / m_range * r.height() / 2);
        p.setPen(QPen(Theme::color(&ThemeColors::accent), 1.5));
        p.drawLine(c, target);
        paintIcon(p, QStringLiteral("movePixels"), QRectF(target - QPointF(7, 7), QSizeF(14, 14)),
                  Theme::color(&ThemeColors::textPrimary));
    }
    void mousePressEvent(QMouseEvent* e) override { drag(e->position()); }
    void mouseMoveEvent(QMouseEvent* e) override {
        if (e->buttons() & Qt::LeftButton) {
            drag(e->position());
        }
    }

private:
    void drag(QPointF pos) {
        const QRectF r = QRectF(rect()).adjusted(1, 1, -1, -1);
        if (onDragged) {
            onDragged(std::clamp((pos.x() - r.center().x()) / (r.width() / 2) * m_range, -m_range, m_range),
                      std::clamp((pos.y() - r.center().y()) / (r.height() / 2) * m_range, -m_range, m_range));
        }
    }
    QImage m_thumb;
    double m_range;
    double m_x = 0, m_y = 0;
};

} // namespace zen::ui
