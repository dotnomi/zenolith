// SPDX-License-Identifier: GPL-3.0-or-later
#include <zen/ui/CurveEditors.h>

#include <zen/effects/PixelMath.h>
#include <zen/ui/Theme.h>
#include <zen/ui/Translate.h>

#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>

#include <algorithm>
#include <cmath>

namespace zen::ui {

using tokens::ThemeColors;

namespace {

QColor channelColor(int channel) {
    switch (channel) {
    case 1: return QColor(230, 60, 60);
    case 2: return QColor(40, 170, 70);
    case 3: return QColor(60, 110, 240);
    default: return Theme::color(&ThemeColors::textPrimary);
    }
}

std::vector<QPointF> identity() { return {QPointF(0, 0), QPointF(255, 255)}; }

} // namespace

CurveEditor::CurveEditor(QWidget* parent) : QWidget(parent) {
    setFixedSize(276, 276);
    setCursor(Qt::CrossCursor);
    setToolTip(tx("Click: add point · Drag: move · Right-click: remove"));
    reset();
}

void CurveEditor::reset() {
    for (auto& p : m_points) {
        p = identity();
    }
    update();
}

void CurveEditor::setPoints(int channel, std::vector<QPointF> points) {
    std::sort(points.begin(), points.end(), [](QPointF a, QPointF b) { return a.x() < b.x(); });
    m_points[std::size_t(channel)] = points.size() >= 2 ? std::move(points) : identity();
    update();
}

void CurveEditor::setChannels(std::vector<int> visible, std::vector<int> edited) {
    m_visible = std::move(visible);
    m_edited = std::move(edited);
    update();
}

QRectF CurveEditor::plot() const { return QRectF(rect()).adjusted(10, 10, -10, -10); }

QPointF CurveEditor::toWidget(QPointF v) const {
    const QRectF r = plot();
    return {r.left() + v.x() / 255.0 * r.width(), r.bottom() - v.y() / 255.0 * r.height()};
}

QPointF CurveEditor::toValue(QPointF w) const {
    const QRectF r = plot();
    return {std::clamp((w.x() - r.left()) / r.width() * 255.0, 0.0, 255.0),
            std::clamp((r.bottom() - w.y()) / r.height() * 255.0, 0.0, 255.0)};
}

int CurveEditor::hit(QPointF pos) const {
    if (m_edited.empty()) {
        return -1;
    }
    const auto& pts = m_points[std::size_t(m_edited.front())];
    for (std::size_t i = 0; i < pts.size(); ++i) {
        const QPointF w = toWidget(pts[i]);
        if (std::hypot(w.x() - pos.x(), w.y() - pos.y()) <= 7) {
            return int(i);
        }
    }
    return -1;
}

void CurveEditor::movePoint(int index, QPointF value) {
    for (int ch : m_edited) {
        auto& pts = m_points[std::size_t(ch)];
        if (index >= int(pts.size())) {
            continue;
        }
        const std::size_t i = std::size_t(index);
        double x = value.x();
        // End points stay at the edge, inner points between their neighbors
        if (i == 0) {
            x = std::min(x, i + 1 < pts.size() ? pts[i + 1].x() - 1 : 255.0);
        } else if (i + 1 == pts.size()) {
            x = std::max(x, pts[i - 1].x() + 1);
        } else {
            x = std::clamp(x, pts[i - 1].x() + 1, pts[i + 1].x() - 1);
        }
        pts[i] = QPointF(x, value.y());
    }
    update();
    if (onChanged) {
        onChanged();
    }
}

void CurveEditor::mousePressEvent(QMouseEvent* e) {
    const int index = hit(e->position());
    if (e->button() == Qt::RightButton) {
        if (index > 0) {
            for (int ch : m_edited) {
                auto& pts = m_points[std::size_t(ch)];
                if (index < int(pts.size()) - 1) {
                    pts.erase(pts.begin() + index);
                }
            }
            update();
            if (onChanged) {
                onChanged();
            }
        }
        return;
    }
    if (index >= 0) {
        m_drag = index;
        return;
    }
    // New point at x; at the same position in all edited channels
    const QPointF v = toValue(e->position());
    for (int ch : m_edited) {
        auto& pts = m_points[std::size_t(ch)];
        auto it = std::find_if(pts.begin(), pts.end(), [&](QPointF p) { return p.x() > v.x(); });
        if (it == pts.begin() || it == pts.end() || std::abs((it - 1)->x() - v.x()) < 1 || std::abs(it->x() - v.x()) < 1) {
            continue;
        }
        m_drag = int(it - pts.begin());
        pts.insert(it, v);
    }
    update();
    if (onChanged) {
        onChanged();
    }
}

void CurveEditor::mouseMoveEvent(QMouseEvent* e) {
    if (m_drag >= 0 && (e->buttons() & Qt::LeftButton)) {
        movePoint(m_drag, toValue(e->position()));
    }
}

void CurveEditor::mouseReleaseEvent(QMouseEvent* /*event*/) { m_drag = -1; }

void CurveEditor::paintEvent(QPaintEvent* /*event*/) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QRectF r = plot();
    p.fillRect(r, Theme::color(&ThemeColors::bgControl));
    // Histogram (brightness) faint in the background
    const auto& h = m_histogram[3];
    const double peak = std::max(1.0, *std::max_element(h.begin(), h.end()));
    QPainterPath hist;
    hist.moveTo(r.bottomLeft());
    for (int i = 0; i < 256; ++i) {
        hist.lineTo(r.left() + i / 255.0 * r.width(), r.bottom() - std::sqrt(h[std::size_t(i)] / peak) * r.height() * 0.9);
    }
    hist.lineTo(r.bottomRight());
    QColor hc = Theme::color(&ThemeColors::textSecondary);
    hc.setAlpha(50);
    p.fillPath(hist, hc);
    // Grid
    QColor grid = Theme::color(&ThemeColors::borderControl);
    p.setPen(QPen(grid, 1));
    for (int i = 1; i < 4; ++i) {
        const double x = r.left() + r.width() * i / 4;
        const double y = r.top() + r.height() * i / 4;
        p.drawLine(QPointF(x, r.top()), QPointF(x, r.bottom()));
        p.drawLine(QPointF(r.left(), y), QPointF(r.right(), y));
    }
    p.drawLine(r.bottomLeft(), r.topRight());
    p.setBrush(Qt::NoBrush);
    p.drawRect(r);
    // Curves
    for (int ch : m_visible) {
        std::vector<double> xy;
        for (QPointF pt : m_points[std::size_t(ch)]) {
            xy.push_back(pt.x());
            xy.push_back(pt.y());
        }
        const effects::Lut lut = effects::curveLut(xy);
        QPainterPath path;
        for (int i = 0; i < 256; ++i) {
            const QPointF w = toWidget(QPointF(i, lut[std::size_t(i)]));
            if (i == 0) {
                path.moveTo(w);
            } else {
                path.lineTo(w);
            }
        }
        const bool edited = std::find(m_edited.begin(), m_edited.end(), ch) != m_edited.end();
        QColor c = channelColor(ch);
        if (!edited) {
            c.setAlpha(110);
        }
        p.setPen(QPen(c, edited ? 2 : 1.2));
        p.drawPath(path);
        if (edited) {
            p.setBrush(Theme::color(&ThemeColors::bgElevated));
            for (QPointF pt : m_points[std::size_t(ch)]) {
                p.drawEllipse(toWidget(pt), 4, 4);
            }
            p.setBrush(Qt::NoBrush);
        }
    }
}

HistogramView::HistogramView(QWidget* parent) : QWidget(parent) { setFixedSize(132, 200); }

void HistogramView::setHistogram(const Histogram& h, std::array<bool, 3> channels) {
    m_histogram = h;
    m_channels = channels;
    update();
}

void HistogramView::paintEvent(QPaintEvent* /*event*/) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QRectF r = QRectF(rect()).adjusted(1, 1, -19, -1);
    p.fillRect(r, Theme::color(&ThemeColors::bgControl));
    double peak = 1;
    for (int ch = 0; ch < 3; ++ch) {
        if (m_channels[std::size_t(ch)]) {
            peak = std::max(peak, *std::max_element(m_histogram[std::size_t(ch)].begin(),
                                                    m_histogram[std::size_t(ch)].end()));
        }
    }
    // Horizontal histogram as in the original: value 255 at the top, 0 at the bottom
    const QColor colors[3] = {QColor(60, 110, 240, 120), QColor(40, 170, 70, 120), QColor(230, 60, 60, 120)};
    for (int ch = 0; ch < 3; ++ch) {
        if (!m_channels[std::size_t(ch)]) {
            continue;
        }
        QPainterPath path;
        path.moveTo(r.left(), r.bottom());
        for (int i = 0; i < 256; ++i) {
            const double y = r.bottom() - i / 255.0 * r.height();
            path.lineTo(r.left() + std::sqrt(m_histogram[std::size_t(ch)][std::size_t(i)] / peak) * r.width(), y);
        }
        path.lineTo(r.left(), r.top());
        p.fillPath(path, colors[ch]);
    }
    p.setPen(QPen(Theme::color(&ThemeColors::borderControl), 1));
    p.drawRect(r);
    // Gradient bar on the right with markers
    const QRectF bar(r.right() + 6, r.top(), 10, r.height());
    QLinearGradient g(bar.bottomLeft(), bar.topLeft());
    g.setColorAt(0, Qt::black);
    g.setColorAt(1, Qt::white);
    p.fillRect(bar, g);
    p.drawRect(bar);
    p.setPen(QPen(Theme::color(&ThemeColors::accent), 2));
    for (double v : {m_low, m_high}) {
        const double y = r.bottom() - v / 255.0 * r.height();
        p.drawLine(QPointF(r.left(), y), QPointF(bar.right(), y));
    }
}

} // namespace zen::ui
