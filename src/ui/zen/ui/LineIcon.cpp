// SPDX-License-Identifier: GPL-3.0-or-later
#include <zen/ui/LineIcon.h>

#include <zen/ui/Theme.h>
#include <zen/ui/Translate.h>

#include <QFile>
#include <QHash>
#include <QIconEngine>
#include <QPainter>
#include <QPixmap>
#include <QRegularExpression>
#include <QXmlStreamReader>

#include <cmath>
#include <numbers>

namespace zen::ui {

namespace {

// --- Path parser --------------------------------------------------------------------------

class PathParser {
public:
    explicit PathParser(QStringView s) : m_s(s) {}

    QPainterPath parse(bool& ok) {
        QPainterPath path;
        QChar cmd;
        QPointF cur;
        QPointF start;
        QPointF lastCtrl;
        QChar lastCmd;
        ok = true;
        while (true) {
            skipSeparators();
            if (m_i >= m_s.size()) {
                break;
            }
            const QChar c = m_s[m_i];
            if (c.isLetter()) {
                cmd = c;
                ++m_i;
            } else if (cmd.isNull()) {
                ok = false;
                return path;
            } else if (cmd == u'M') {
                cmd = u'L'; // implicit repetition after M is L
            } else if (cmd == u'm') {
                cmd = u'l';
            }
            const bool rel = cmd.isLower();
            const QPointF base = rel ? cur : QPointF();
            switch (cmd.toUpper().unicode()) {
            case 'M': {
                const QPointF p = point(base);
                path.moveTo(p);
                cur = start = p;
                break;
            }
            case 'L': {
                cur = point(base);
                path.lineTo(cur);
                break;
            }
            case 'H': {
                const double x = number();
                cur.setX(rel ? cur.x() + x : x);
                path.lineTo(cur);
                break;
            }
            case 'V': {
                const double y = number();
                cur.setY(rel ? cur.y() + y : y);
                path.lineTo(cur);
                break;
            }
            case 'C': {
                const QPointF c1 = point(base);
                const QPointF c2 = point(base);
                const QPointF p = point(base);
                path.cubicTo(c1, c2, p);
                lastCtrl = c2;
                cur = p;
                break;
            }
            case 'S': {
                const bool prevCubic = lastCmd.toUpper() == u'C' || lastCmd.toUpper() == u'S';
                const QPointF c1 = prevCubic ? 2 * cur - lastCtrl : cur;
                const QPointF c2 = point(base);
                const QPointF p = point(base);
                path.cubicTo(c1, c2, p);
                lastCtrl = c2;
                cur = p;
                break;
            }
            case 'Q': {
                const QPointF c1 = point(base);
                const QPointF p = point(base);
                path.quadTo(c1, p);
                lastCtrl = c1;
                cur = p;
                break;
            }
            case 'T': {
                const bool prevQuad = lastCmd.toUpper() == u'Q' || lastCmd.toUpper() == u'T';
                const QPointF c1 = prevQuad ? 2 * cur - lastCtrl : cur;
                const QPointF p = point(base);
                path.quadTo(c1, p);
                lastCtrl = c1;
                cur = p;
                break;
            }
            case 'A': {
                const double rx = number();
                const double ry = number();
                const double rot = number();
                const bool large = flag();
                const bool sweep = flag();
                const QPointF p = point(base);
                arcTo(path, cur, rx, ry, rot, large, sweep, p);
                cur = p;
                break;
            }
            case 'Z': {
                path.closeSubpath();
                cur = start;
                break;
            }
            default:
                ok = false;
                return path;
            }
            if (m_error) {
                ok = false;
                return path;
            }
            lastCmd = cmd;
        }
        return path;
    }

private:
    void skipSeparators() {
        while (m_i < m_s.size() && (m_s[m_i].isSpace() || m_s[m_i] == u',')) {
            ++m_i;
        }
    }

    double number() {
        skipSeparators();
        const qsizetype begin = m_i;
        if (m_i < m_s.size() && (m_s[m_i] == u'-' || m_s[m_i] == u'+')) {
            ++m_i;
        }
        bool dot = false;
        bool digits = false;
        while (m_i < m_s.size()) {
            const QChar c = m_s[m_i];
            if (c.isDigit()) {
                digits = true;
            } else if (c == u'.' && !dot) {
                dot = true;
            } else {
                break;
            }
            ++m_i;
        }
        if (m_i < m_s.size() && (m_s[m_i] == u'e' || m_s[m_i] == u'E')) {
            ++m_i;
            if (m_i < m_s.size() && (m_s[m_i] == u'-' || m_s[m_i] == u'+')) {
                ++m_i;
            }
            while (m_i < m_s.size() && m_s[m_i].isDigit()) {
                ++m_i;
            }
        }
        bool ok = false;
        const double v = m_s.mid(begin, m_i - begin).toDouble(&ok);
        if (!digits || !ok) {
            m_error = true;
            return 0;
        }
        return v;
    }

    bool flag() {
        skipSeparators();
        if (m_i < m_s.size() && (m_s[m_i] == u'0' || m_s[m_i] == u'1')) {
            return m_s[m_i++] == u'1';
        }
        m_error = true;
        return false;
    }

    QPointF point(QPointF base) {
        const double x = number();
        const double y = number();
        return base + QPointF(x, y);
    }

    /// Elliptical arc per SVG 1.1, appendix F.6.5, approximated by cubic curves.
    static void arcTo(QPainterPath& path, QPointF p1, double rx, double ry, double rotation, bool large, bool sweep,
                      QPointF p2) {
        if (rx == 0 || ry == 0 || p1 == p2) {
            path.lineTo(p2);
            return;
        }
        rx = std::abs(rx);
        ry = std::abs(ry);
        const double phi = rotation * std::numbers::pi / 180.0;
        const double cosPhi = std::cos(phi);
        const double sinPhi = std::sin(phi);
        const double dx2 = (p1.x() - p2.x()) / 2;
        const double dy2 = (p1.y() - p2.y()) / 2;
        const double x1p = cosPhi * dx2 + sinPhi * dy2;
        const double y1p = -sinPhi * dx2 + cosPhi * dy2;
        const double lambda = (x1p * x1p) / (rx * rx) + (y1p * y1p) / (ry * ry);
        if (lambda > 1) {
            rx *= std::sqrt(lambda);
            ry *= std::sqrt(lambda);
        }
        const double num = rx * rx * ry * ry - rx * rx * y1p * y1p - ry * ry * x1p * x1p;
        const double den = rx * rx * y1p * y1p + ry * ry * x1p * x1p;
        double coef = den == 0 ? 0 : std::sqrt(std::max(0.0, num / den));
        if (large == sweep) {
            coef = -coef;
        }
        const double cxp = coef * rx * y1p / ry;
        const double cyp = -coef * ry * x1p / rx;
        const double cx = cosPhi * cxp - sinPhi * cyp + (p1.x() + p2.x()) / 2;
        const double cy = sinPhi * cxp + cosPhi * cyp + (p1.y() + p2.y()) / 2;

        auto angle = [](double ux, double uy, double vx, double vy) {
            return std::atan2(ux * vy - uy * vx, ux * vx + uy * vy);
        };
        const double theta1 = angle(1, 0, (x1p - cxp) / rx, (y1p - cyp) / ry);
        double dtheta = angle((x1p - cxp) / rx, (y1p - cyp) / ry, (-x1p - cxp) / rx, (-y1p - cyp) / ry);
        if (!sweep && dtheta > 0) {
            dtheta -= 2 * std::numbers::pi;
        } else if (sweep && dtheta < 0) {
            dtheta += 2 * std::numbers::pi;
        }

        const int segments = std::max(1, int(std::ceil(std::abs(dtheta) / (std::numbers::pi / 2) - 1e-9)));
        const double delta = dtheta / segments;
        const double t = 4.0 / 3.0 * std::tan(delta / 4);
        auto pointAt = [&](double a) {
            return QPointF(cx + rx * std::cos(a) * cosPhi - ry * std::sin(a) * sinPhi,
                           cy + rx * std::cos(a) * sinPhi + ry * std::sin(a) * cosPhi);
        };
        auto derivAt = [&](double a) {
            return QPointF(-rx * std::sin(a) * cosPhi - ry * std::cos(a) * sinPhi,
                           -rx * std::sin(a) * sinPhi + ry * std::cos(a) * cosPhi);
        };
        double a1 = theta1;
        for (int i = 0; i < segments; ++i) {
            const double a2 = a1 + delta;
            const QPointF e1 = pointAt(a1);
            const QPointF e2 = (i == segments - 1) ? p2 : pointAt(a2);
            path.cubicTo(e1 + t * derivAt(a1), e2 - t * derivAt(a2), e2);
            a1 = a2;
        }
    }

    QStringView m_s;
    qsizetype m_i = 0;
    bool m_error = false;
};

// --- Element attributes ---------------------------------------------------------------------

struct Style {
    QString fill = QStringLiteral("none");
    QString stroke = QStringLiteral("currentColor");
    qreal strokeWidth = -1;
    qreal fillOpacity = 1;
    qreal strokeOpacity = 1;
    QVector<qreal> dash;
};

double attr(const QXmlStreamAttributes& a, QLatin1String name, double fallback = 0) {
    bool ok = false;
    const double v = a.value(name).toDouble(&ok);
    return ok ? v : fallback;
}

void applyStyle(Style& style, const QXmlStreamAttributes& a, bool root) {
    if (a.hasAttribute(QLatin1String("fill"))) {
        style.fill = a.value(QLatin1String("fill")).toString();
    }
    if (a.hasAttribute(QLatin1String("stroke"))) {
        style.stroke = a.value(QLatin1String("stroke")).toString();
    }
    if (!root && a.hasAttribute(QLatin1String("stroke-width"))) {
        style.strokeWidth = attr(a, QLatin1String("stroke-width"), -1);
    }
    if (a.hasAttribute(QLatin1String("fill-opacity"))) {
        style.fillOpacity = attr(a, QLatin1String("fill-opacity"), 1);
    }
    if (a.hasAttribute(QLatin1String("stroke-opacity"))) {
        style.strokeOpacity = attr(a, QLatin1String("stroke-opacity"), 1);
    }
    if (a.hasAttribute(QLatin1String("stroke-dasharray"))) {
        style.dash.clear();
        const auto parts = a.value(QLatin1String("stroke-dasharray")).toString().split(QRegularExpression(QStringLiteral("[ ,]+")),
                                                                                         Qt::SkipEmptyParts);
        for (const QString& p : parts) {
            style.dash.append(p.toDouble());
        }
    }
}

LineIcon::Fill fillKind(const QString& fill) {
    if (fill == QLatin1String("none")) {
        return LineIcon::Fill::None;
    }
    if (fill == QLatin1String("url(#iconGrad)")) {
        return LineIcon::Fill::LinearFade;
    }
    if (fill == QLatin1String("url(#iconGradRefl)")) {
        return LineIcon::Fill::LinearReflected;
    }
    if (fill == QLatin1String("url(#iconGradRadial)")) {
        return LineIcon::Fill::Radial;
    }
    if (fill == QLatin1String("url(#checkerSmall)")) {
        return LineIcon::Fill::Checker;
    }
    return LineIcon::Fill::Color;
}

// --- QIconEngine ------------------------------------------------------------------------------

class LineIconEngine final : public QIconEngine {
public:
    explicit LineIconEngine(QString name) : m_name(std::move(name)) {}

    void paint(QPainter* painter, const QRect& rect, QIcon::Mode mode, QIcon::State state) override {
        QColor color = Theme::color(&tokens::ThemeColors::icon);
        if (mode == QIcon::Disabled) {
            color = Theme::color(&tokens::ThemeColors::textDisabled);
        } else if (mode == QIcon::Selected || mode == QIcon::Active || state == QIcon::On) {
            color = Theme::color(&tokens::ThemeColors::accentFg);
        }
        paintIcon(*painter, m_name, rect, color);
    }

    QPixmap pixmap(const QSize& size, QIcon::Mode mode, QIcon::State state) override {
        QPixmap pm(size);
        pm.fill(Qt::transparent);
        QPainter p(&pm);
        paint(&p, QRect(QPoint(), size), mode, state);
        return pm;
    }

    QIconEngine* clone() const override { return new LineIconEngine(m_name); }
    QString key() const override { return QStringLiteral("zen-line-icon"); }

private:
    QString m_name;
};

} // namespace

QPainterPath LineIcon::parsePath(QStringView data, bool* ok) {
    PathParser parser(data);
    bool success = false;
    QPainterPath path = parser.parse(success);
    if (ok) {
        *ok = success;
    }
    path.setFillRule(Qt::WindingFill);
    return path;
}

std::shared_ptr<const LineIcon> LineIcon::parse(const QByteArray& svg, QString* error) {
    auto icon = std::make_shared<LineIcon>();
    QXmlStreamReader xml(svg);
    Style rootStyle;
    int defsDepth = 0;
    while (!xml.atEnd()) {
        xml.readNext();
        if (xml.isEndElement() && xml.name() == QLatin1String("defs")) {
            --defsDepth;
            continue;
        }
        if (!xml.isStartElement()) {
            continue;
        }
        const auto name = xml.name();
        const auto a = xml.attributes();
        if (name == QLatin1String("svg")) {
            applyStyle(rootStyle, a, true);
            const auto vb = a.value(QLatin1String("viewBox")).toString().split(u' ', Qt::SkipEmptyParts);
            if (vb.size() == 4) {
                icon->m_viewSize = vb[2].toDouble();
            }
            continue;
        }
        if (name == QLatin1String("defs")) {
            ++defsDepth;
            continue;
        }
        if (defsDepth > 0) {
            continue;
        }
        Style style = rootStyle;
        applyStyle(style, a, false);
        QPainterPath path;
        if (name == QLatin1String("path")) {
            bool ok = false;
            path = parsePath(a.value(QLatin1String("d")), &ok);
            if (!ok) {
                if (error) {
                    *error = tx("Invalid path: ") + a.value(QLatin1String("d")).toString();
                }
                return std::make_shared<LineIcon>();
            }
        } else if (name == QLatin1String("rect")) {
            const QRectF r(attr(a, QLatin1String("x")), attr(a, QLatin1String("y")), attr(a, QLatin1String("width")),
                           attr(a, QLatin1String("height")));
            const double rx = attr(a, QLatin1String("rx"));
            const double ry = a.hasAttribute(QLatin1String("ry")) ? attr(a, QLatin1String("ry")) : rx;
            path.addRoundedRect(r, rx, ry);
        } else if (name == QLatin1String("circle")) {
            const double r = attr(a, QLatin1String("r"));
            path.addEllipse(QPointF(attr(a, QLatin1String("cx")), attr(a, QLatin1String("cy"))), r, r);
        } else if (name == QLatin1String("ellipse")) {
            path.addEllipse(QPointF(attr(a, QLatin1String("cx")), attr(a, QLatin1String("cy"))),
                            attr(a, QLatin1String("rx")), attr(a, QLatin1String("ry")));
        } else if (name == QLatin1String("line")) {
            path.moveTo(attr(a, QLatin1String("x1")), attr(a, QLatin1String("y1")));
            path.lineTo(attr(a, QLatin1String("x2")), attr(a, QLatin1String("y2")));
        } else {
            continue; // ignore unknown elements
        }
        Shape shape;
        shape.path = path;
        shape.fill = fillKind(style.fill);
        shape.stroke = style.stroke != QLatin1String("none");
        shape.fillOpacity = style.fillOpacity;
        shape.strokeOpacity = style.strokeOpacity;
        shape.strokeWidth = style.strokeWidth;
        shape.dash = style.dash;
        icon->m_shapes.push_back(std::move(shape));
    }
    if (xml.hasError()) {
        if (error) {
            *error = xml.errorString();
        }
        return std::make_shared<LineIcon>();
    }
    return icon;
}

std::shared_ptr<const LineIcon> LineIcon::load(const QString& name) {
    static QHash<QString, std::shared_ptr<const LineIcon>> cache;
    auto it = cache.find(name);
    if (it != cache.end()) {
        return it.value();
    }
    // Plugins give the absolute path of their SVG; built-in icons are named.
    QFile file(name.startsWith(u'/') ? name : QStringLiteral(":/icons/%1.svg").arg(name));
    std::shared_ptr<const LineIcon> icon =
        file.open(QIODevice::ReadOnly) ? parse(file.readAll()) : std::make_shared<LineIcon>();
    cache.insert(name, icon);
    return icon;
}

QRectF LineIcon::bounds() const {
    QRectF r;
    for (const Shape& s : m_shapes) {
        r = r.united(s.path.boundingRect());
    }
    return r;
}

void LineIcon::paint(QPainter& painter, const QRectF& target, const QColor& color, qreal strokeWidthPx) const {
    if (m_shapes.empty() || target.isEmpty()) {
        return;
    }
    const qreal scale = std::min(target.width(), target.height()) / m_viewSize;
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing, true);
    painter.translate(target.center() - QPointF(m_viewSize, m_viewSize) * scale / 2);
    painter.scale(scale, scale);
    for (const Shape& s : m_shapes) {
        if (s.fill != Fill::None) {
            const QRectF b = s.path.boundingRect();
            QColor c = color;
            c.setAlphaF(c.alphaF() * s.fillOpacity);
            QColor clear = c;
            clear.setAlpha(0);
            QBrush brush(c);
            if (s.fill == Fill::LinearFade || s.fill == Fill::LinearReflected) {
                QLinearGradient g(b.topLeft(), b.topRight());
                g.setColorAt(0, c);
                if (s.fill == Fill::LinearFade) {
                    g.setColorAt(1, clear);
                } else {
                    g.setColorAt(0.5, clear);
                    g.setColorAt(1, c);
                }
                brush = QBrush(g);
            } else if (s.fill == Fill::Radial) {
                QRadialGradient g(b.center(), std::max(b.width(), b.height()) / 2);
                g.setColorAt(0, clear);
                g.setColorAt(1, c);
                brush = QBrush(g);
            } else if (s.fill == Fill::Checker) {
                QImage checker(4, 4, QImage::Format_ARGB32_Premultiplied);
                checker.fill(Qt::white);
                for (int y = 0; y < 4; ++y) {
                    for (int x = 0; x < 4; ++x) {
                        if ((x < 2) == (y < 2)) {
                            checker.setPixelColor(x, y, QColor(0xCC, 0xCC, 0xCC));
                        }
                    }
                }
                brush = QBrush(checker);
                brush.setTransform(QTransform::fromScale(0.5, 0.5));
            }
            painter.fillPath(s.path, brush);
        }
        if (s.stroke) {
            const qreal width = s.strokeWidth > 0 ? s.strokeWidth : strokeWidthPx / scale;
            QColor c = color;
            c.setAlphaF(c.alphaF() * s.strokeOpacity);
            QPen pen(c, width, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
            if (!s.dash.isEmpty()) {
                QVector<qreal> pattern;
                for (qreal d : s.dash) {
                    pattern.append(d / width); // Qt measures dash patterns in stroke widths
                }
                pen.setDashPattern(pattern);
                pen.setCapStyle(Qt::FlatCap);
            }
            painter.strokePath(s.path, pen);
        }
    }
    painter.restore();
}

void paintIcon(QPainter& painter, const QString& name, const QRectF& target, const QColor& color) {
    LineIcon::load(name)->paint(painter, target, color, tokens::metrics::iconStroke);
}

QIcon lineIcon(const QString& name) { return QIcon(new LineIconEngine(name)); }

} // namespace zen::ui
