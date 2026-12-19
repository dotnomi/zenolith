// SPDX-License-Identifier: GPL-3.0-or-later
#include <zen/ui/EffectDialog.h>

#include <zen/core/RotateZoom.h>
#include <zen/core/TiledSurface.h>
#include <zen/effects/PixelMath.h>
#include <zen/ui/CurveEditors.h>
#include <zen/ui/FieldWidgets.h>
#include <zen/ui/LineIcon.h>
#include <zen/ui/PropertyForm.h>
#include <zen/ui/Theme.h>
#include <zen/ui/Widgets.h>
#include <zen/ui/Translate.h>

#include <QAbstractSlider>
#include <QAbstractSpinBox>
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

QLabel* caption(const QString& text, QWidget* parent) { return fieldCaption(text, parent); }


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
    : ModernDialog(tx(effect.info().name), parent), m_effect(effect), m_document(document),
      m_schema(effect.schema()), m_values(std::move(initial)), m_env(env), m_layer(document.activeLayerIndex()),
      m_before(document.layer(m_layer).surface.snapshot()), m_source(core::readSurface(document.layer(m_layer).surface)) {
    setObjectName(QString::fromStdString(effect.info().id));
    setMinimumWidth(420);
    m_previewTimer.setSingleShot(true);
    m_previewTimer.setInterval(10);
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
    m_form = new PropertyForm(m_schema, m_values, sourceThumbnail(), this);
    contentLayout()->addWidget(m_form);
    // Properties without a label (e.g. exposure): screen readers announce the effect.
    for (QWidget* w : m_form->findChildren<QWidget*>()) {
        if ((qobject_cast<QAbstractSlider*>(w) || qobject_cast<QAbstractSpinBox*>(w)) && w->accessibleName().isEmpty()) {
            w->setAccessibleName(tx(m_effect.info().name));
        }
    }
    connect(m_form, &PropertyForm::changed, this, [this] {
        m_values = m_form->values();
        valueChanged();
    });
}

void EffectDialog::buildCurves() {
    // Values: "mode" (0 luminosity, 1 RGB), lists "luminosity", "red", "green", "blue" (x0, y0, x1, y1, …)
    static const char* kLists[4] = {"luminosity", "red", "green", "blue"};
    auto* top = new QHBoxLayout;
    auto* mode = new QComboBox(this);
    mode->setObjectName(QStringLiteral("mode"));
    mode->addItems({tx("Luminosity"), tx("RGB")});
    top->addWidget(caption(tx("Transfer map:"), this));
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
    auto* lum = new QCheckBox(tx("Luminosity"), this);
    lum->setChecked(true);
    lum->setEnabled(false);
    QCheckBox* rgb[3];
    const QString names[3] = {tx("Red"), tx("Green"), tx("Blue")};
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
    auto* tip = new QLabel(tx("Tip: Click to add a control point, drag to move it, right-click to remove it."),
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
    auto* reset = addButton(tx("Reset"), false, kKeepOpen);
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
    row->addLayout(column(tx("Input"), inView, {inHigh, inLow}));
    row->addLayout(column(tx("Output"), outView, {outHigh, gamma, outLow}));
    contentLayout()->addLayout(row);
    auto* checks = new QHBoxLayout;
    QCheckBox* channel[3];
    const QString names[3] = {tx("R"), tx("G"), tx("B")};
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

    auto* autoButton = addButton(tx("Auto"), false, kKeepOpen);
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
    auto* reset = addButton(tx("Reset"), false, kKeepOpen);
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

QImage EffectDialog::sourceThumbnail() const {
    QImage thumb(m_source.width(), m_source.height(), QImage::Format_ARGB32);
    for (int y = 0; y < m_source.height(); ++y) {
        std::memcpy(thumb.scanLine(y), m_source.row(y), std::size_t(m_source.width()) * 4);
    }
    return thumb;
}

void EffectDialog::setNumber(const QString& id, double value) {
    if (m_form != nullptr) {
        m_form->setNumber(id, value);
    } else if (auto setter = m_setters.value(id)) {
        setter(value);
    } else {
        m_values.setNumber(id.toStdString(), value);
        valueChanged();
    }
}

void EffectDialog::valueChanged() { schedulePreview(); }

/// Live preview as in the original, also while dragging: a running computation is not
/// canceled but finished and shown; after that it continues right away with the newest values.
/// The timer only bundles closely successive changes and is not restarted,
/// so that fast slider movements do not starve the preview.
void EffectDialog::schedulePreview() {
    ++m_generation;
    if (!m_rendering && !m_previewTimer.isActive()) {
        m_previewTimer.start();
    }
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
    m_rendering = true;
    const int generation = m_generation;
    // Copy values: the worker must not read anything from the dialog
    m_worker = std::thread([this, generation, values = m_values, selection = m_document.selection()] {
        core::ImageBuffer out;
        const bool ok = effects::runEffect(m_effect, m_source, out, values, m_env, selection, &m_cancel);
        if (m_cancel) {
            return; // dialog is closing or restoring: report nothing more
        }
        QMetaObject::invokeMethod(
            this, [this, generation, ok, result = std::move(out)] { applyResult(generation, ok, result); },
            Qt::QueuedConnection);
    });
}

void EffectDialog::applyResult(int generation, bool ok, const core::ImageBuffer& result) {
    if (!m_rendering || generation < m_shown) {
        return; // discarded (restored) or outdated
    }
    m_rendering = false;
    if (ok && result.size == m_source.size) {
        // An intermediate state is also newer than what was shown so far
        core::writeLayerPixels(m_document, m_layer, result);
        m_shown = generation;
    }
    if (generation != m_generation) {
        startRender(); // changed meanwhile: continue right away with the newest values
    }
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
    m_rendering = false;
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
