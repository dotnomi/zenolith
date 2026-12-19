// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QColor>
#include <QObject>
#include <QVector>
#include <QWidget>

#include <array>
#include <functional>

class QLineEdit;
class QSpinBox;

namespace zen::ui {

/// Color in HSV space with stable hue: for gray (S = 0) or black (V = 0) the last
/// chosen hue is kept so that sliders and color wheel do not jump.
struct HsvaColor {
    double h = 0; ///< 0 … 360
    double s = 0; ///< 0 … 1
    double v = 0; ///< 0 … 1
    int a = 255;

    [[nodiscard]] QColor toColor() const;
    /// Takes `c`; hue and saturation of `previous` stay where `c` does not define them.
    static HsvaColor fromColor(const QColor& c, const HsvaColor& previous);
    static HsvaColor fromColor(const QColor& c) { return fromColor(c, HsvaColor{0, 0, 0, 255}); }
};

/// Color wheel: angle = hue, distance from center = saturation (full brightness).
class ColorWheel : public QWidget {
    Q_OBJECT

public:
    explicit ColorWheel(QWidget* parent = nullptr);
    void setColor(const HsvaColor& color);
    [[nodiscard]] QSize sizeHint() const override { return {148, 148}; }
    [[nodiscard]] bool hasHeightForWidth() const override { return true; }
    [[nodiscard]] int heightForWidth(int w) const override { return w; }

signals:
    void picked(double hue, double saturation);

protected:
    void paintEvent(QPaintEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;

private:
    [[nodiscard]] QRectF wheelRect() const;
    void pickAt(QPointF pos);

    HsvaColor m_color;
    QImage m_wheel;
};

/// Horizontal or vertical slider with a gradient as track (RGB/HSV/alpha, brightness).
class GradientSlider : public QWidget {
    Q_OBJECT

public:
    GradientSlider(Qt::Orientation orientation, int maximum, QWidget* parent = nullptr);
    void setValue(int value);
    [[nodiscard]] int value() const { return m_value; }
    [[nodiscard]] int maximum() const { return m_max; }
    /// Gradient of the track from 0 to maximum (vertical: from bottom to top).
    void setStops(const QVector<QColor>& stops);
    void setCheckered(bool checkered) { m_checkered = checkered; }
    [[nodiscard]] QSize sizeHint() const override;

signals:
    void valueEdited(int value);

protected:
    void paintEvent(QPaintEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void wheelEvent(QWheelEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;

private:
    [[nodiscard]] QRectF trackRect() const;
    void edit(int value);
    void setFromPosition(QPointF pos);

    Qt::Orientation m_orientation;
    int m_max;
    int m_value = 0;
    QVector<QColor> m_stops;
    bool m_checkered = false;
};

/// Edits a color: color wheel with brightness bar (`wheelPart`) plus hex, RGB, HSV and
/// transparency with gradient sliders (`sliderPart`). The owner places both parts itself,
/// so that the colors panel and the color dialog keep their own grid.
class ColorEditor : public QObject {
    Q_OBJECT

public:
    explicit ColorEditor(QWidget* parent);

    [[nodiscard]] QWidget* wheelPart() const { return m_wheelPart; }
    [[nodiscard]] QWidget* sliderPart() const { return m_sliderPart; }
    /// Vertical transparency bar next to the brightness bar (for views without `sliderPart`).
    void setAlphaBarVisible(bool visible);

    void setColor(const QColor& color);
    [[nodiscard]] QColor color() const { return m_exact; }

signals:
    /// Only on changes by the user, also while dragging.
    void colorEdited(const QColor& color);

private:
    enum Channel { R, G, B, H, S, V, A, ChannelCount };

    void apply(const HsvaColor& color, bool fromUser, const QWidget* source = nullptr, bool exactSet = false);
    void refresh(const QWidget* source);
    void editChannel(Channel channel, int value);

    HsvaColor m_color;
    QColor m_exact; ///< exact 8-bit color (RGB/hex input stays unaltered)
    QWidget* m_wheelPart;
    QWidget* m_sliderPart;
    ColorWheel* m_wheel;
    GradientSlider* m_valueBar;
    GradientSlider* m_alphaBar;
    QLineEdit* m_hex;
    std::array<GradientSlider*, ChannelCount> m_sliders{};
    std::array<QSpinBox*, ChannelCount> m_spins{};
    bool m_updating = false;
};

/// Color palette as a grid (16 columns): left-click = primary, right-click = secondary color,
/// Shift + click replaces the swatch with the primary color (as in the original ⚠︎).
class PaletteGrid : public QWidget {
    Q_OBJECT

public:
    explicit PaletteGrid(QWidget* parent = nullptr);
    void setColors(const QVector<QColor>& colors);
    [[nodiscard]] const QVector<QColor>& colors() const { return m_colors; }
    /// Show only the first `rows` rows (0 = all), e.g. in the compact colors panel.
    void setVisibleRows(int rows);
    [[nodiscard]] int visibleRows() const { return m_visibleRows; }
    [[nodiscard]] QSize sizeHint() const override;
    [[nodiscard]] QSize minimumSizeHint() const override { return sizeHint(); }

signals:
    void colorClicked(int index, Qt::MouseButton button, Qt::KeyboardModifiers modifiers);

protected:
    void paintEvent(QPaintEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;

private:
    [[nodiscard]] int indexAt(QPointF pos) const;
    [[nodiscard]] int shownCount() const;
    QVector<QColor> m_colors;
    int m_visibleRows = 0;
};

/// Draw a color over a checkerboard (for semi-transparent colors).
void paintColorWithChecker(class QPainter& p, const QRectF& rect, const QColor& color, qreal radius);

} // namespace zen::ui
