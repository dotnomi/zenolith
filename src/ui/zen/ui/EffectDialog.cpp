// SPDX-License-Identifier: GPL-3.0-or-later
#include <zen/ui/EffectDialog.h>

#include <zen/core/RotateZoom.h>
#include <zen/core/TiledSurface.h>
#include <zen/effects/PixelMath.h>
#include <zen/ui/CurveEditors.h>
#include <zen/ui/FieldWidgets.h>
#include <zen/ui/LineIcon.h>
#include <zen/ui/Theme.h>
#include <zen/ui/Widgets.h>

#include <QCheckBox>
#include <QComboBox>
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QGuiApplication>
#include <QPainterPath>
#include <QLabel>
#include <QPushButton>
#include <QRandomGenerator>
#include <QSpinBox>
#include <QTabWidget>
#include <QVBoxLayout>

#include <cstring>
#include <map>
#include <numbers>

namespace zen::ui {

namespace m = tokens::metrics;
using effects::Property;
using effects::PropertyKind;

namespace {

QLabel* caption(const QString& text, QWidget* parent) {
    auto* l = new QLabel(text, parent);
    l->setProperty("role", QStringLiteral("secondary"));
    return l;
}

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

QString gradientCss(effects::SliderStyle style) {
    QString stops;
    switch (style) {
    case effects::SliderStyle::Hue:
        stops = QStringLiteral("stop:0 #00ffff, stop:0.167 #0000ff, stop:0.333 #ff00ff, stop:0.5 #ff0000, "
                               "stop:0.667 #ffff00, stop:0.833 #00ff00, stop:1 #00ffff");
        break;
    case effects::SliderStyle::Saturation:
        stops = QStringLiteral("stop:0 #808080, stop:1 #ff3030");
        break;
    case effects::SliderStyle::Lightness:
        stops = QStringLiteral("stop:0 #000000, stop:0.5 #808080, stop:1 #ffffff");
        break;
    case effects::SliderStyle::Temperature:
        stops = QStringLiteral("stop:0 #4f8cff, stop:0.5 #e8e8e8, stop:1 #ff9a3c");
        break;
    case effects::SliderStyle::Tint:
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

Histogram histogramOf(const core::ImageBuffer& img, const core::Rect& area) {
    Histogram h{};
    for (int y = area.top(); y < area.bottom(); ++y) {
        for (int x = area.left(); x < area.right(); ++x) {
            const core::ColorBgra c = img.at(x, y);
            if (c.a == 0) {
                continue;
            }
            h[0][c.b] += 1;
            h[1][c.g] += 1;
            h[2][c.r] += 1;
            h[3][std::size_t(effects::luma(c))] += 1;
        }
    }
    return h;
}

core::Rect effectArea(const core::Document& doc) {
    return doc.selection().isEmpty() ? doc.bounds() : doc.selection().bounds().intersected(doc.bounds());
}

// Last used values per effect (as in the original: the dialog opens with the last values).
std::map<std::string, effects::PropertyValues>& lastValues() {
    static std::map<std::string, effects::PropertyValues> values;
    return values;
}
const effects::Effect* g_lastEffect = nullptr;

} // namespace

EffectDialog::EffectDialog(const effects::Effect& effect, core::Document& document, effects::PropertyValues initial,
                           effects::EffectEnvironment env, QWidget* parent)
    : ModernDialog(QString::fromStdString(effect.info().name), parent), m_effect(effect), m_document(document),
      m_schema(effect.schema()), m_values(std::move(initial)), m_env(env), m_layer(document.activeLayerIndex()),
      m_before(document.layer(m_layer).surface.snapshot()), m_source(core::readSurface(document.layer(m_layer).surface)) {
    setObjectName(QString::fromStdString(effect.info().id));
    setMinimumWidth(420);
    m_previewTimer.setSingleShot(true);
    m_previewTimer.setInterval(30);
    connect(&m_previewTimer, &QTimer::timeout, this, &EffectDialog::startRender);
    connect(this, &QDialog::rejected, this, &EffectDialog::restore);
    build();
    addOkCancel();
    schedulePreview();
}

EffectDialog::~EffectDialog() { stopWorker(); }

void EffectDialog::build() {
    if (m_effect.info().id == "curves") {
        buildCurves();
        return;
    }
    if (m_effect.info().id == "levels") {
        buildLevels();
        return;
    }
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
        contentLayout()->addWidget(tabWidget);
    }
    for (const Property& p : m_schema) {
        QVBoxLayout* target = pages.value(QString::fromStdString(p.tab), contentLayout());
        QWidget* parent = target->parentWidget() ? target->parentWidget() : this;
        if (!tabs.empty() && p.tab.empty()) {
            target = contentLayout();
            parent = this;
        }
        QWidget* w = createField(p, parent);
        target->addWidget(w);
        m_fields.insert(QString::fromStdString(p.id), w);
    }
    for (auto* l : pages) {
        l->addStretch(1);
    }
    // Fields enabled by a checkbox
    for (const Property& p : m_schema) {
        if (p.enabledBy.empty()) {
            continue;
        }
        QWidget* field = m_fields.value(QString::fromStdString(p.id));
        auto* box = qobject_cast<QCheckBox*>(m_fields.value(QString::fromStdString(p.enabledBy)));
        if (field && box) {
            field->setEnabled(box->isChecked());
            connect(box, &QCheckBox::toggled, field, &QWidget::setEnabled);
        }
    }
}

QWidget* EffectDialog::createField(const Property& p, QWidget* parent) {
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
        if (!label.isEmpty() && p.enabledBy.empty()) {
            col->addWidget(caption(label, box));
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
            valueChanged();
        };
        m_setters.insert(id, [f](double v) { f->setValue(v); });
        col->addWidget(f);
        break;
    }
    case PropertyKind::Angle: {
        col->addWidget(caption(label, box));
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
            valueChanged();
        };
        connect(spin, &QDoubleSpinBox::valueChanged, this, [set, this](double v) {
            set(v);
            valueChanged();
        });
        connect(reset, &QAbstractButton::clicked, this, [set, this, p] {
            set(p.defaultValue);
            valueChanged();
        });
        m_setters.insert(id, [set, this](double v) {
            set(v);
            valueChanged();
        });
        break;
    }
    case PropertyKind::Pan: {
        col->addWidget(caption(label, box));
        auto* row = new QHBoxLayout;
        row->setSpacing(10);
        QImage thumb(m_source.width(), m_source.height(), QImage::Format_ARGB32);
        for (int y = 0; y < m_source.height(); ++y) {
            std::memcpy(thumb.scanLine(y), m_source.row(y), std::size_t(m_source.width()) * 4);
        }
        auto* pad = new PanPad(thumb.scaled(148, 148, Qt::KeepAspectRatio, Qt::SmoothTransformation), box, 1.0);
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
            valueChanged();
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
        row->addWidget(caption(label + QLatin1Char(':'), box));
        row->addWidget(combo);
        row->addStretch(1);
        col->addLayout(row);
        connect(combo, &QComboBox::currentIndexChanged, this, [this, p](int i) {
            m_values.setNumber(p.id, i);
            valueChanged();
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
            valueChanged();
        });
        m_setters.insert(id, [check](double v) { check->setChecked(v != 0); });
        // The checkbox itself is the field (for enabledBy)
        m_fields.insert(id, check);
        return check;
    }
    case PropertyKind::Color: {
        col->addWidget(caption(label, box));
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
                valueChanged();
            }
        });
        connect(reset, &QAbstractButton::clicked, this, [this, swatch, p] {
            swatch->setColor(toQColor(p.defaultColor));
            m_values.setColor(p.id, p.defaultColor);
            valueChanged();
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
            valueChanged();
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

void EffectDialog::buildCurves() {
    // Values: "mode" (0 luminosity, 1 RGB), lists "luminosity", "red", "green", "blue" (x0, y0, x1, y1, …)
    static const char* kLists[4] = {"luminosity", "red", "green", "blue"};
    auto* top = new QHBoxLayout;
    auto* mode = new QComboBox(this);
    mode->setObjectName(QStringLiteral("mode"));
    mode->addItems({QStringLiteral("Luminosity"), QStringLiteral("RGB")});
    top->addWidget(caption(QStringLiteral("Transfer map:"), this));
    top->addWidget(mode);
    top->addStretch(1);
    contentLayout()->addLayout(top);

    auto* editor = new CurveEditor(this);
    editor->setObjectName(QStringLiteral("curveEditor"));
    editor->setHistogram(histogramOf(m_source, effectArea(m_document)));
    for (int ch = 0; ch < 4; ++ch) {
        const std::vector<double>& xy = m_values.list(kLists[ch]);
        std::vector<QPointF> pts;
        for (std::size_t i = 0; i + 1 < xy.size(); i += 2) {
            pts.emplace_back(xy[i], xy[i + 1]);
        }
        editor->setPoints(ch, pts);
    }
    auto* row = new QHBoxLayout;
    row->addWidget(editor);
    auto* checks = new QVBoxLayout;
    auto* lum = new QCheckBox(QStringLiteral("Luminosity"), this);
    lum->setChecked(true);
    lum->setEnabled(false);
    QCheckBox* rgb[3];
    const QString names[3] = {QStringLiteral("Red"), QStringLiteral("Green"), QStringLiteral("Blue")};
    checks->addWidget(lum);
    for (int i = 0; i < 3; ++i) {
        rgb[i] = new QCheckBox(names[i], this);
        rgb[i]->setObjectName(QStringLiteral("curve-") + QString::fromLatin1(kLists[i + 1]));
        rgb[i]->setChecked(true);
        checks->addWidget(rgb[i]);
    }
    checks->addStretch(1);
    row->addLayout(checks);
    contentLayout()->addLayout(row);
    auto* tip = new QLabel(QStringLiteral("Tip: Click to add a control point, drag to move it, "
                                          "right-click to remove it."),
                           this);
    tip->setWordWrap(true);
    tip->setProperty("role", QStringLiteral("secondary"));
    contentLayout()->addWidget(tip);

    auto sync = [editor, mode, lum, rgb] {
        const bool isRgb = mode->currentIndex() == 1;
        lum->setVisible(!isRgb);
        std::vector<int> visible, edited;
        if (!isRgb) {
            visible = edited = {0};
        } else {
            visible = {1, 2, 3};
            for (int i = 0; i < 3; ++i) {
                if (rgb[i]->isChecked()) {
                    edited.push_back(i + 1);
                }
            }
        }
        for (QCheckBox* c : rgb) {
            c->setVisible(isRgb);
        }
        editor->setChannels(visible, edited);
    };
    auto store = [this, editor] {
        for (int ch = 0; ch < 4; ++ch) {
            std::vector<double> xy;
            for (QPointF p : editor->points(ch)) {
                xy.push_back(p.x());
                xy.push_back(p.y());
            }
            m_values.setList(kLists[ch], xy);
        }
        valueChanged();
    };
    mode->setCurrentIndex(m_values.choice("mode"));
    sync();
    connect(mode, &QComboBox::currentIndexChanged, this, [this, sync](int i) {
        m_values.setNumber("mode", i);
        sync();
        valueChanged();
    });
    for (QCheckBox* c : rgb) {
        connect(c, &QCheckBox::toggled, this, sync);
    }
    editor->onChanged = store;
    auto* reset = addButton(QStringLiteral("Reset"), false, kKeepOpen);
    connect(reset, &QPushButton::clicked, this, [editor, store] {
        editor->reset();
        store();
    });
}

void EffectDialog::buildLevels() {
    // Values: list "levels" with, per channel B, G, R: input low/high, output low/high, gamma
    std::vector<double> levels = m_values.list("levels");
    if (levels.size() != 15) {
        levels.clear();
        for (int ch = 0; ch < 3; ++ch) {
            levels.insert(levels.end(), {0, 255, 0, 255, 1});
        }
        m_values.setList("levels", levels);
    }
    const Histogram inputHist = histogramOf(m_source, effectArea(m_document));
    auto* row = new QHBoxLayout;
    row->setSpacing(16);
    auto column = [this](const QString& title, HistogramView* view, std::vector<QWidget*> fields) {
        auto* col = new QVBoxLayout;
        col->addWidget(caption(title, this));
        auto* inner = new QHBoxLayout;
        inner->addWidget(view);
        auto* f = new QVBoxLayout;
        for (std::size_t i = 0; i < fields.size(); ++i) {
            if (i > 0) {
                f->addStretch(1);
            }
            f->addWidget(fields[i]);
        }
        inner->addLayout(f);
        col->addLayout(inner);
        return col;
    };
    auto spin = [this](const char* id, int max) {
        auto* s = new QSpinBox(this);
        s->setObjectName(QString::fromLatin1(id));
        s->setRange(0, max);
        s->setFixedWidth(72);
        return s;
    };
    auto* inHigh = spin("inHigh", 255);
    auto* inLow = spin("inLow", 255);
    auto* outHigh = spin("outHigh", 255);
    auto* outLow = spin("outLow", 255);
    auto* gamma = new QDoubleSpinBox(this);
    gamma->setObjectName(QStringLiteral("gamma"));
    gamma->setRange(0.1, 10);
    gamma->setDecimals(2);
    gamma->setSingleStep(0.05);
    gamma->setFixedWidth(72);
    auto* inView = new HistogramView(this);
    auto* outView = new HistogramView(this);
    row->addLayout(column(QStringLiteral("Input"), inView, {inHigh, inLow}));
    row->addLayout(column(QStringLiteral("Output"), outView, {outHigh, gamma, outLow}));
    contentLayout()->addLayout(row);
    auto* checks = new QHBoxLayout;
    QCheckBox* channel[3];
    const QString names[3] = {QStringLiteral("R"), QStringLiteral("G"), QStringLiteral("B")};
    for (int i = 0; i < 3; ++i) {
        channel[i] = new QCheckBox(names[i], this);
        channel[i]->setChecked(true);
        checks->addWidget(channel[i]);
    }
    checks->addStretch(1);
    contentLayout()->addLayout(checks);

    // Channel index in the list: B = 0, G = 1, R = 2; checkboxes R, G, B
    auto selected = [channel] {
        std::vector<int> idx;
        for (int i = 0; i < 3; ++i) {
            if (channel[i]->isChecked()) {
                idx.push_back(2 - i);
            }
        }
        return idx;
    };
    auto refreshViews = [this, inView, outView, inputHist, channel] {
        const std::array<bool, 3> on = {channel[2]->isChecked(), channel[1]->isChecked(), channel[0]->isChecked()};
        inView->setHistogram(inputHist, on);
        // Output histogram from the level tables
        const std::vector<double>& lv = m_values.list("levels");
        Histogram out{};
        for (int ch = 0; ch < 3; ++ch) {
            const std::size_t o = std::size_t(ch) * 5;
            for (int v = 0; v < 256; ++v) {
                const double t = std::clamp((v - lv[o]) / std::max(1.0, lv[o + 1] - lv[o]), 0.0, 1.0);
                const double mapped = lv[o + 2] + std::pow(t, 1 / std::max(0.01, lv[o + 4])) * (lv[o + 3] - lv[o + 2]);
                out[std::size_t(ch)][std::size_t(std::clamp(int(std::lround(mapped)), 0, 255))] +=
                    inputHist[std::size_t(ch)][std::size_t(v)];
            }
        }
        outView->setHistogram(out, on);
    };
    bool* loading = new bool(false);
    connect(this, &QObject::destroyed, this, [loading] { delete loading; });
    auto load = [this, selected, inHigh, inLow, outHigh, outLow, gamma, inView, outView, loading] {
        const std::vector<int> idx = selected();
        if (idx.empty()) {
            return;
        }
        const std::vector<double>& lv = m_values.list("levels");
        const std::size_t o = std::size_t(idx.front()) * 5;
        *loading = true;
        inLow->setValue(int(lv[o]));
        inHigh->setValue(int(lv[o + 1]));
        outLow->setValue(int(lv[o + 2]));
        outHigh->setValue(int(lv[o + 3]));
        gamma->setValue(lv[o + 4]);
        *loading = false;
        inView->setMarkers(lv[o], lv[o + 1]);
        outView->setMarkers(lv[o + 2], lv[o + 3]);
    };
    auto store = [this, selected, inHigh, inLow, outHigh, outLow, gamma, inView, outView, refreshViews, loading] {
        if (*loading) {
            return;
        }
        std::vector<double> lv = m_values.list("levels");
        for (int ch : selected()) {
            const std::size_t o = std::size_t(ch) * 5;
            lv[o] = inLow->value();
            lv[o + 1] = std::max(inLow->value() + 1, inHigh->value());
            lv[o + 2] = outLow->value();
            lv[o + 3] = outHigh->value();
            lv[o + 4] = gamma->value();
        }
        m_values.setList("levels", lv);
        inView->setMarkers(inLow->value(), inHigh->value());
        outView->setMarkers(outLow->value(), outHigh->value());
        refreshViews();
        valueChanged();
    };
    for (QSpinBox* s : {inHigh, inLow, outHigh, outLow}) {
        connect(s, &QSpinBox::valueChanged, this, store);
    }
    connect(gamma, &QDoubleSpinBox::valueChanged, this, store);
    for (QCheckBox* c : channel) {
        connect(c, &QCheckBox::toggled, this, [load, refreshViews] {
            load();
            refreshViews();
        });
    }
    load();
    refreshViews();

    auto* autoButton = addButton(QStringLiteral("Auto"), false, kKeepOpen);
    autoButton->setObjectName(QStringLiteral("auto"));
    connect(autoButton, &QPushButton::clicked, this, [this, inputHist, load, refreshViews] {
        std::vector<double> lv = m_values.list("levels");
        for (int ch = 0; ch < 3; ++ch) {
            const auto& h = inputHist[std::size_t(ch)];
            double total = 0;
            for (double v : h) {
                total += v;
            }
            const double clip = total / 200;
            int lo = 0, hi = 255;
            double acc = 0;
            while (lo < 254 && acc + h[std::size_t(lo)] <= clip) {
                acc += h[std::size_t(lo++)];
            }
            acc = 0;
            while (hi > lo + 1 && acc + h[std::size_t(hi)] <= clip) {
                acc += h[std::size_t(hi--)];
            }
            const std::size_t o = std::size_t(ch) * 5;
            lv[o] = lo;
            lv[o + 1] = hi;
            lv[o + 2] = 0;
            lv[o + 3] = 255;
            lv[o + 4] = 1;
        }
        m_values.setList("levels", lv);
        load();
        refreshViews();
        valueChanged();
    });
    auto* reset = addButton(QStringLiteral("Reset"), false, kKeepOpen);
    connect(reset, &QPushButton::clicked, this, [this, load, refreshViews] {
        std::vector<double> lv;
        for (int ch = 0; ch < 3; ++ch) {
            lv.insert(lv.end(), {0, 255, 0, 255, 1});
        }
        m_values.setList("levels", lv);
        load();
        refreshViews();
        valueChanged();
    });
}

void EffectDialog::setNumber(const QString& id, double value) {
    if (auto setter = m_setters.value(id)) {
        setter(value);
    } else {
        m_values.setNumber(id.toStdString(), value);
        valueChanged();
    }
}

void EffectDialog::valueChanged() { schedulePreview(); }

void EffectDialog::schedulePreview() {
    ++m_generation;
    m_cancel = true;
    m_previewTimer.start();
}

void EffectDialog::stopWorker() {
    m_cancel = true;
    if (m_worker.joinable()) {
        m_worker.join();
    }
}

void EffectDialog::startRender() {
    stopWorker();
    m_cancel = false;
    const int generation = m_generation;
    // Copy values: the worker must not read anything from the dialog
    m_worker = std::thread([this, generation, values = m_values, selection = m_document.selection()] {
        core::ImageBuffer out;
        if (effects::runEffect(m_effect, m_source, out, values, m_env, selection, &m_cancel)) {
            QMetaObject::invokeMethod(
                this, [this, generation, result = std::move(out)] { applyResult(generation, result); },
                Qt::QueuedConnection);
        }
    });
}

void EffectDialog::applyResult(int generation, const core::ImageBuffer& result) {
    if (generation != m_generation || result.size != m_source.size) {
        return;
    }
    core::writeLayerPixels(m_document, m_layer, result);
    m_shown = generation;
}

bool EffectDialog::waitForPreview(int timeoutMs) {
    QElapsedTimer timer;
    timer.start();
    while (m_shown != m_generation && timer.elapsed() < timeoutMs) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
    }
    return m_shown == m_generation;
}

void EffectDialog::restore() {
    m_previewTimer.stop();
    stopWorker();
    core::TiledSurface& surface = m_document.layer(m_layer).surface;
    for (int i = 0; i < surface.tileCount(); ++i) {
        if (surface.tileAt(i) != m_before[std::size_t(i)]) {
            surface.setTileAt(i, m_before[std::size_t(i)]);
        }
    }
    m_document.notifyPixelsChanged(m_layer, m_document.bounds());
    ++m_generation; // discard late results
}

bool EffectDialog::commit() {
    restore();
    return effects::applyEffect(m_document, m_effect, m_values, m_env);
}

bool runEffectInteractive(const effects::Effect& effect, core::Document& document,
                          const effects::EffectEnvironment& env, QWidget* parent, bool repeat) {
    const effects::EffectInfo info = effect.info();
    effects::PropertyValues values = effects::PropertyValues::defaults(effect.schema());
    if (auto it = lastValues().find(info.id); it != lastValues().end()) {
        values = it->second;
    }
    if (!info.hasDialog || repeat) {
        const bool changed = effects::applyEffect(document, effect, values, env);
        if (info.hasDialog || info.category != "Adjustments") {
            g_lastEffect = &effect;
        }
        return changed;
    }
    // Without a parent window: GNOME/Mutter would otherwise dim the main window behind modal dialogs,
    // and the live preview on the canvas could not be judged with faithful colors.
    EffectDialog dialog(effect, document, values, env, nullptr);
    if (parent) {
        dialog.adjustSize();
        const QRect area = parent->window()->frameGeometry();
        dialog.move(area.center() - QPoint(dialog.width() / 2, dialog.height() / 2));
    }
    if (dialog.exec() != QDialog::Accepted) {
        return false;
    }
    lastValues()[info.id] = dialog.values();
    if (info.category != "Adjustments") {
        g_lastEffect = &effect;
    }
    return dialog.commit();
}

const effects::Effect* lastEffect() { return g_lastEffect; }

} // namespace zen::ui
