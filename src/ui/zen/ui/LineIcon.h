// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QColor>
#include <QIcon>
#include <QPainterPath>
#include <QString>
#include <QVector>

#include <memory>
#include <vector>

class QPainter;

namespace zen::ui {

/// Monochrome line icon from resources/icons.
///
/// Reads exactly the SVG subset that the icons in resources/icons use: path, rect,
/// circle, ellipse, line with fill/stroke = currentColor, dash patterns, opacity and the
/// named gradients of the gradient tool icons. The stroke width is independent of the
/// display size (1.5 px), the color comes from the caller.
class LineIcon {
public:
    enum class Fill { None, Color, LinearFade, LinearReflected, Radial, Checker };

    struct Shape {
        QPainterPath path;
        Fill fill = Fill::None;
        bool stroke = true;
        qreal fillOpacity = 1.0;
        qreal strokeOpacity = 1.0;
        qreal strokeWidth = -1.0; ///< in icon units; < 0 = default width in device pixels
        QVector<qreal> dash;      ///< in icon units
    };

    /// Loads ":/icons/<name>.svg" (cached). Returns an empty icon if it is missing.
    [[nodiscard]] static std::shared_ptr<const LineIcon> load(const QString& name);
    [[nodiscard]] static std::shared_ptr<const LineIcon> parse(const QByteArray& svg, QString* error = nullptr);
    /// SVG path syntax (M, L, H, V, C, S, Q, T, A, Z – absolute and relative).
    [[nodiscard]] static QPainterPath parsePath(QStringView data, bool* ok = nullptr);

    void paint(QPainter& painter, const QRectF& target, const QColor& color, qreal strokeWidthPx = 1.5) const;

    [[nodiscard]] bool isEmpty() const { return m_shapes.empty(); }
    [[nodiscard]] const std::vector<Shape>& shapes() const { return m_shapes; }
    [[nodiscard]] QRectF bounds() const;

private:
    std::vector<Shape> m_shapes;
    qreal m_viewSize = 16;
};

/// Draws an icon centered in `target` (edge length `size`).
void paintIcon(QPainter& painter, const QString& name, const QRectF& target, const QColor& color);

/// QIcon that uses the theme color depending on the state (normal, active, disabled).
[[nodiscard]] QIcon lineIcon(const QString& name);

} // namespace zen::ui
