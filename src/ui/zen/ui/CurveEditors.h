// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// Custom editors of the adjustments "Curves" (ADJ-04) and "Levels" (ADJ-07).

#include <QColor>
#include <QPointF>
#include <QWidget>

#include <array>
#include <functional>
#include <vector>

namespace zen::ui {

/// Histogram 0 … 255 per channel (B, G, R, brightness).
using Histogram = std::array<std::array<double, 256>, 4>;

/// Curve editor: grid, histogram, curves with control points. Click sets a point,
/// dragging moves it, right-click removes it (the end points stay).
class CurveEditor : public QWidget {
public:
    explicit CurveEditor(QWidget* parent);

    /// Channels: 0 = luminosity, 1 = red, 2 = green, 3 = blue.
    void setPoints(int channel, std::vector<QPointF> points);
    [[nodiscard]] const std::vector<QPointF>& points(int channel) const {
        return m_points[std::size_t(channel)];
    }
    /// Visible/edited channels (luminosity mode: only 0).
    void setChannels(std::vector<int> visible, std::vector<int> edited);
    void setHistogram(const Histogram& h) {
        m_histogram = h;
        update();
    }
    void reset();

    std::function<void()> onChanged;

protected:
    void paintEvent(QPaintEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;

private:
    [[nodiscard]] QRectF plot() const;
    [[nodiscard]] QPointF toWidget(QPointF v) const;
    [[nodiscard]] QPointF toValue(QPointF w) const;
    [[nodiscard]] int hit(QPointF pos) const;
    void movePoint(int index, QPointF value);

    std::array<std::vector<QPointF>, 4> m_points;
    std::vector<int> m_visible{0};
    std::vector<int> m_edited{0};
    Histogram m_histogram{};
    int m_drag = -1;
};

/// Histogram view with gradient and markers for black/white point.
class HistogramView : public QWidget {
public:
    explicit HistogramView(QWidget* parent);
    void setHistogram(const Histogram& h, std::array<bool, 3> channels);
    void setMarkers(double low, double high) {
        m_low = low;
        m_high = high;
        update();
    }

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    Histogram m_histogram{};
    std::array<bool, 3> m_channels{true, true, true};
    double m_low = 0, m_high = 255;
};

} // namespace zen::ui
