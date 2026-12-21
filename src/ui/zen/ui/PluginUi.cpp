// SPDX-License-Identifier: GPL-3.0-or-later
// The user interface functions of the plugin API (building blocks, dialogs, drawing).
#include <zen/ui/PluginUi.h>

#include <zen/core/Property.h>
#include <zen/ui/Dialogs.h>
#include <zen/ui/PropertyForm.h>
#include <zen/ui/Theme.h>
#include <zen/ui/Translate.h>
#include <zen/ui/Widgets.h>

#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QHash>
#include <QHeaderView>
#include <QImage>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMouseEvent>
#include <QPainter>
#include <QPointer>
#include <QProgressBar>
#include <QPushButton>
#include <QSet>
#include <QTabWidget>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <cmath>

namespace zen::ui {

namespace {

// --- Handles ------------------------------------------------------------------------------------
// zen_widget* is the QWidget*. Only widgets created here and still alive are accepted, so that a
// plugin using a handle of a closed dialog does nothing instead of crashing.

QSet<const QWidget*>& liveWidgets() {
    static QSet<const QWidget*> set;
    return set;
}

constexpr const char* kKind = "zenKind";
constexpr const char* kControl = "zenControl";
constexpr const char* kSilent = "zenSilent";

enum class Kind {
    Column, Row, Grid, Group, Tabs, Text, Button, Toggle, Slider, Number, TextField, Choice, Color, Angle, Pan,
    List, Tree, Image, Progress, Canvas
};

QWidget* live(zen_widget* w) {
    auto* widget = reinterpret_cast<QWidget*>(w);
    return w && liveWidgets().contains(widget) ? widget : nullptr;
}

Kind kindOf(const QWidget* w) { return static_cast<Kind>(w->property(kKind).toInt()); }

zen_widget* handle(QWidget* w, Kind kind) {
    w->setProperty(kKind, int(kind));
    liveWidgets().insert(w);
    QObject::connect(w, &QObject::destroyed, [w] { liveWidgets().remove(w); });
    return reinterpret_cast<zen_widget*>(w);
}

template <typename T>
T* control(QWidget* w) {
    return qobject_cast<T*>(w->property(kControl).value<QObject*>());
}

QString str(const char* text) { return text ? QString::fromUtf8(text) : QString(); }

zen_color toZen(const QColor& c) { return {uint8_t(c.blue()), uint8_t(c.green()), uint8_t(c.red()), uint8_t(c.alpha())}; }
QColor toQt(zen_color c) { return QColor(c.r, c.g, c.b, c.a); }

QImage imageOf(const zen_bitmap* b) {
    if (!b || !b->pixels || b->width <= 0 || b->height <= 0 || b->stride < b->width) {
        return {};
    }
    // BGRA in memory = ARGB32 on little endian; copied, the plugin keeps its pixels.
    return QImage(reinterpret_cast<const uchar*>(b->pixels), b->width, b->height, qsizetype(b->stride) * 4,
                  QImage::Format_ARGB32)
        .copy();
}

/// Calls a plugin callback unless the value was set by the plugin itself.
void notify(QWidget* w, zen_widget_fn fn, void* user) {
    if (fn && liveWidgets().contains(w) && !w->property(kSilent).toBool()) {
        fn(user, reinterpret_cast<zen_widget*>(w));
    }
}

struct Silent {
    explicit Silent(QWidget* w) : widget(w) { widget->setProperty(kSilent, true); }
    ~Silent() { widget->setProperty(kSilent, false); }
    Silent(const Silent&) = delete;
    Silent& operator=(const Silent&) = delete;
    QWidget* widget;
};

/// Adds a new building block to its container; null if the parent is no container.
bool place(zen_widget* parentHandle, QWidget* child) {
    QWidget* parent = live(parentHandle);
    if (!parent) {
        delete child;
        return false;
    }
    switch (kindOf(parent)) {
    case Kind::Column:
    case Kind::Row:
    case Kind::Group:
        child->setParent(parent);
        static_cast<QBoxLayout*>(parent->layout())->addWidget(child);
        return true;
    case Kind::Grid: {
        auto* grid = static_cast<QGridLayout*>(parent->layout());
        const int columns = std::max(1, parent->property("zenColumns").toInt());
        const int n = parent->property("zenCount").toInt();
        child->setParent(parent);
        grid->addWidget(child, n / columns, n % columns);
        parent->setProperty("zenCount", n + 1);
        return true;
    }
    default:
        delete child;
        return false;
    }
}

zen_widget* placed(zen_widget* parent, QWidget* child, Kind kind) {
    return place(parent, child) ? handle(child, kind) : nullptr;
}

QWidget* box(bool horizontal) {
    auto* w = new QWidget;
    QBoxLayout* layout = horizontal ? static_cast<QBoxLayout*>(new QHBoxLayout(w)) : new QVBoxLayout(w);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(8);
    return w;
}

/// A label above a control (number, text field, choice).
QWidget* labeled(const char* label, QWidget* field) {
    auto* w = new QWidget;
    auto* v = new QVBoxLayout(w);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(4);
    if (label && *label) {
        auto* caption = new QLabel(QString::fromUtf8(label), w);
        caption->setObjectName(QStringLiteral("zenLabel"));
        caption->setProperty("role", QStringLiteral("secondary")); // like the labels of sliders
        v->addWidget(caption);
    }
    v->addWidget(field);
    field->setParent(w);
    w->setProperty(kControl, QVariant::fromValue<QObject*>(field));
    return w;
}

/// Builds the form of a slider, angle, center or color field again with other values.
QHash<const QWidget*, std::function<void(core::PropertyValues)>>& formBuilders() {
    static QHash<const QWidget*, std::function<void(core::PropertyValues)>> map;
    return map;
}

/// Slider, angle, center and color fields come from the effect dialogs (PropertyForm).
QWidget* propertyField(core::Property property, zen_widget_fn fn, void* user) {
    auto* w = new QWidget;
    auto* v = new QVBoxLayout(w);
    v->setContentsMargins(0, 0, 0, 0);
    const core::PropertySchema schema{std::move(property)};
    auto build = [w, v, fn, user, schema](core::PropertyValues values) {
        if (auto* old = control<PropertyForm>(w)) {
            v->removeWidget(old);
            old->deleteLater();
        }
        auto* form = new PropertyForm(schema, std::move(values), QImage(), w);
        v->addWidget(form);
        w->setProperty(kControl, QVariant::fromValue<QObject*>(form));
        QObject::connect(form, &PropertyForm::changed, w, [w, fn, user] { notify(w, fn, user); });
    };
    build(core::PropertyValues::defaults(schema));
    formBuilders().insert(w, build);
    QObject::connect(w, &QObject::destroyed, [w] { formBuilders().remove(w); });
    return w;
}

void rebuildForm(QWidget* w, core::PropertyValues values) {
    if (formBuilders().contains(w)) {
        formBuilders()[w](std::move(values));
    }
}

QStringList items(const char* const* list, uint32_t count) {
    QStringList out;
    for (uint32_t i = 0; list && i < count && i < 10000; ++i) {
        out << str(list[i]);
    }
    return out;
}

// --- Containers ---------------------------------------------------------------------------------

zen_widget* uiRow(zen_widget* p) { return placed(p, box(true), Kind::Row); }
zen_widget* uiColumn(zen_widget* p) { return placed(p, box(false), Kind::Column); }

zen_widget* uiGrid(zen_widget* p, int32_t columns) {
    auto* w = new QWidget;
    auto* grid = new QGridLayout(w);
    grid->setContentsMargins(0, 0, 0, 0);
    grid->setSpacing(8);
    w->setProperty("zenColumns", std::clamp(columns, 1, 64));
    return placed(p, w, Kind::Grid);
}

zen_widget* uiGroup(zen_widget* p, const char* title) {
    QWidget* w = box(false);
    auto* caption = new CaptionLabel(str(title), w);
    static_cast<QBoxLayout*>(w->layout())->addWidget(caption);
    w->setProperty(kControl, QVariant::fromValue<QObject*>(caption));
    return placed(p, w, Kind::Group);
}

zen_widget* uiTabs(zen_widget* p) { return placed(p, new QTabWidget, Kind::Tabs); }

zen_widget* uiTab(zen_widget* tabs, const char* title) {
    QWidget* t = live(tabs);
    auto* tabWidget = t && kindOf(t) == Kind::Tabs ? qobject_cast<QTabWidget*>(t) : nullptr;
    if (!tabWidget) {
        return nullptr;
    }
    QWidget* page = box(false);
    page->layout()->setContentsMargins(8, 8, 8, 8);
    static_cast<QBoxLayout*>(page->layout())->addStretch(0);
    tabWidget->addTab(page, str(title));
    return handle(page, Kind::Column);
}

// --- Controls -----------------------------------------------------------------------------------

zen_widget* uiText(zen_widget* p, const char* text) {
    auto* label = new QLabel(str(text));
    label->setWordWrap(true);
    label->setTextFormat(Qt::PlainText);
    return placed(p, label, Kind::Text);
}

zen_widget* uiButton(zen_widget* p, const char* text, zen_widget_fn fn, void* user) {
    auto* button = new QPushButton(str(text));
    button->setAutoDefault(false);
    zen_widget* h = placed(p, button, Kind::Button);
    if (h) {
        QObject::connect(button, &QPushButton::clicked, button, [button, fn, user] { notify(button, fn, user); });
    }
    return h;
}

zen_widget* uiToggle(zen_widget* p, const char* label, int32_t checked, zen_widget_fn fn, void* user) {
    auto* box = new QCheckBox(str(label));
    box->setChecked(checked != 0);
    zen_widget* h = placed(p, box, Kind::Toggle);
    if (h) {
        QObject::connect(box, &QCheckBox::toggled, box, [box, fn, user] { notify(box, fn, user); });
    }
    return h;
}

zen_widget* uiSlider(zen_widget* p, const char* label, double min, double max, double value, int32_t decimals,
                     zen_slider_style style, zen_widget_fn fn, void* user) {
    max = std::max(min, max);
    value = std::clamp(value, min, max);
    core::Property property =
        decimals <= 0 ? core::Property::integer("value", str(label).toStdString(), int(std::lround(min)),
                                                int(std::lround(max)), int(std::lround(value)))
                      : core::Property::real("value", str(label).toStdString(), min, max, value, std::min(decimals, 6));
    if (style >= ZEN_SLIDER_PLAIN && style <= ZEN_SLIDER_TINT) {
        property.style = static_cast<core::SliderStyle>(style);
    }
    return placed(p, propertyField(std::move(property), fn, user), Kind::Slider);
}

zen_widget* uiNumber(zen_widget* p, const char* label, double min, double max, double value, int32_t decimals,
                     zen_widget_fn fn, void* user) {
    auto* spin = new QDoubleSpinBox;
    spin->setDecimals(std::clamp(decimals, 0, 6));
    spin->setRange(min, std::max(min, max));
    spin->setValue(value);
    QWidget* w = labeled(label, spin);
    zen_widget* h = placed(p, w, Kind::Number);
    if (h) {
        QObject::connect(spin, &QDoubleSpinBox::valueChanged, w, [w, fn, user] { notify(w, fn, user); });
    }
    return h;
}

zen_widget* uiTextField(zen_widget* p, const char* label, const char* text, zen_widget_fn fn, void* user) {
    auto* edit = new QLineEdit(str(text));
    QWidget* w = labeled(label, edit);
    zen_widget* h = placed(p, w, Kind::TextField);
    if (h) {
        QObject::connect(edit, &QLineEdit::textChanged, w, [w, fn, user] { notify(w, fn, user); });
    }
    return h;
}

zen_widget* uiChoice(zen_widget* p, const char* label, const char* const* list, uint32_t count, int32_t index,
                     zen_widget_fn fn, void* user) {
    auto* combo = new QComboBox;
    combo->addItems(items(list, count));
    combo->setCurrentIndex(index);
    QWidget* w = labeled(label, combo);
    zen_widget* h = placed(p, w, Kind::Choice);
    if (h) {
        QObject::connect(combo, &QComboBox::currentIndexChanged, w, [w, fn, user] { notify(w, fn, user); });
    }
    return h;
}

zen_widget* uiColor(zen_widget* p, const char* label, zen_color color, int32_t alpha, zen_widget_fn fn, void* user) {
    core::Property property = core::Property::color("value", str(label).toStdString(), {color.b, color.g, color.r, color.a},
                                                    alpha != 0);
    return placed(p, propertyField(std::move(property), fn, user), Kind::Color);
}

zen_widget* uiAngle(zen_widget* p, const char* label, double degrees, zen_widget_fn fn, void* user) {
    return placed(p, propertyField(core::Property::angle("value", str(label).toStdString(), degrees), fn, user),
                  Kind::Angle);
}

zen_widget* uiPan(zen_widget* p, const char* label, double x, double y, zen_widget_fn fn, void* user) {
    return placed(p, propertyField(core::Property::pan("value", str(label).toStdString(), {x, y}), fn, user),
                  Kind::Pan);
}

zen_widget* uiList(zen_widget* p, const char* const* list, uint32_t count, int32_t index, zen_widget_fn fn, void* user) {
    auto* widget = new QListWidget;
    widget->addItems(items(list, count));
    widget->setCurrentRow(index);
    widget->setMinimumHeight(96);
    zen_widget* h = placed(p, widget, Kind::List);
    if (h) {
        QObject::connect(widget, &QListWidget::currentRowChanged, widget, [widget, fn, user] { notify(widget, fn, user); });
    }
    return h;
}

QHash<const QWidget*, QVector<QTreeWidgetItem*>>& treeItems() {
    static QHash<const QWidget*, QVector<QTreeWidgetItem*>> map;
    return map;
}

zen_widget* uiTree(zen_widget* p, zen_widget_fn fn, void* user) {
    auto* tree = new QTreeWidget;
    tree->setHeaderHidden(true);
    tree->setMinimumHeight(120);
    zen_widget* h = placed(p, tree, Kind::Tree);
    if (h) {
        QObject::connect(tree, &QObject::destroyed, [tree] { treeItems().remove(tree); });
        QObject::connect(tree, &QTreeWidget::currentItemChanged, tree, [tree, fn, user] { notify(tree, fn, user); });
    }
    return h;
}

class ImageBlock : public QLabel {
public:
    void setImage(const QImage& image) {
        m_image = image;
        const QImage shown = image.width() > 320 ? image.scaledToWidth(320, Qt::SmoothTransformation) : image;
        setPixmap(QPixmap::fromImage(shown));
    }
    [[nodiscard]] const QImage& image() const { return m_image; }

private:
    QImage m_image;
};

zen_widget* uiImage(zen_widget* p, const zen_bitmap* bitmap) {
    auto* label = new ImageBlock;
    label->setAlignment(Qt::AlignCenter);
    label->setImage(imageOf(bitmap));
    return placed(p, label, Kind::Image);
}

zen_widget* uiProgress(zen_widget* p, double value) {
    auto* bar = new QProgressBar;
    bar->setRange(0, 1000);
    bar->setValue(int(std::lround(std::clamp(value, 0.0, 1.0) * 1000)));
    bar->setTextVisible(false);
    return placed(p, bar, Kind::Progress);
}

class CanvasBlock : public QWidget {
public:
    explicit CanvasBlock(const zen_canvas_desc& desc) : m_desc(desc) {
        setFocusPolicy(Qt::StrongFocus);
        setMinimumHeight(std::clamp(desc.height, 16, 2000));
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    }
    [[nodiscard]] QSize sizeHint() const override {
        return {std::clamp(m_desc.width, 16, 2000), std::clamp(m_desc.height, 16, 2000)};
    }

protected:
    void paintEvent(QPaintEvent* /*event*/) override {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        m_desc.draw(m_desc.user, self(), reinterpret_cast<zen_painter*>(&painter));
    }
    void mousePressEvent(QMouseEvent* e) override { pointer(m_desc.pointer_down, e); }
    void mouseMoveEvent(QMouseEvent* e) override {
        if (e->buttons() != Qt::NoButton) {
            pointer(m_desc.pointer_move, e);
        }
    }
    void mouseReleaseEvent(QMouseEvent* e) override { pointer(m_desc.pointer_up, e); }
    void keyPressEvent(QKeyEvent* e) override {
        if (!m_desc.key) {
            QWidget::keyPressEvent(e);
            return;
        }
        static const QHash<int, zen_key> keys = {
            {Qt::Key_Backspace, ZEN_KEY_BACKSPACE}, {Qt::Key_Delete, ZEN_KEY_DELETE}, {Qt::Key_Left, ZEN_KEY_LEFT},
            {Qt::Key_Right, ZEN_KEY_RIGHT},         {Qt::Key_Up, ZEN_KEY_UP},         {Qt::Key_Down, ZEN_KEY_DOWN},
            {Qt::Key_Home, ZEN_KEY_HOME},           {Qt::Key_End, ZEN_KEY_END},       {Qt::Key_Return, ZEN_KEY_RETURN},
            {Qt::Key_Enter, ZEN_KEY_RETURN},        {Qt::Key_Escape, ZEN_KEY_ESCAPE}};
        const zen_key key = keys.value(e->key(), ZEN_KEY_NONE);
        const QByteArray text = key == ZEN_KEY_NONE ? e->text().toUtf8() : QByteArray();
        zen_key_event event{};
        event.size = sizeof(zen_key_event);
        event.key = key;
        event.text = text.constData();
        event.modifiers = modifiers(e->modifiers());
        if (!m_desc.key(m_desc.user, self(), &event)) {
            QWidget::keyPressEvent(e);
        }
    }

private:
    static uint32_t modifiers(Qt::KeyboardModifiers m) {
        return (m & Qt::ShiftModifier ? uint32_t(ZEN_MODIFIER_SHIFT) : 0u) |
               (m & Qt::ControlModifier ? uint32_t(ZEN_MODIFIER_CTRL) : 0u) |
               (m & Qt::AltModifier ? uint32_t(ZEN_MODIFIER_ALT) : 0u);
    }
    void pointer(zen_canvas_pointer_fn fn, QMouseEvent* e) {
        if (!fn) {
            return;
        }
        zen_pointer_event event{};
        event.size = sizeof(zen_pointer_event);
        event.x = e->position().x();
        event.y = e->position().y();
        const Qt::MouseButton b = e->button() != Qt::NoButton ? e->button()
                                  : (e->buttons() & Qt::LeftButton)  ? Qt::LeftButton
                                  : (e->buttons() & Qt::RightButton) ? Qt::RightButton
                                                                     : Qt::MiddleButton;
        event.button = b == Qt::LeftButton ? ZEN_BUTTON_LEFT : b == Qt::RightButton ? ZEN_BUTTON_RIGHT : ZEN_BUTTON_MIDDLE;
        event.modifiers = modifiers(e->modifiers());
        event.pressure = 1.0;
        fn(m_desc.user, self(), &event);
    }
    zen_widget* self() { return reinterpret_cast<zen_widget*>(this); }

    zen_canvas_desc m_desc;
};

zen_widget* uiCanvas(zen_widget* p, const zen_canvas_desc* source) {
    zen_canvas_desc desc{};
    if (!source || source->size < ZEN_SIZE_UP_TO(zen_canvas_desc, user) || !source->draw) {
        plugins::host::warn(nullptr, QStringLiteral("zen_ui_canvas: the description is incomplete"));
        return nullptr;
    }
    std::memcpy(&desc, source, std::min<std::size_t>(source->size, sizeof desc));
    desc.size = sizeof desc;
    return placed(p, new CanvasBlock(desc), Kind::Canvas);
}

// --- Access -------------------------------------------------------------------------------------

double widgetValue(zen_widget* h) {
    QWidget* w = live(h);
    if (!w) {
        return 0;
    }
    switch (kindOf(w)) {
    case Kind::Toggle: return static_cast<QCheckBox*>(w)->isChecked() ? 1 : 0;
    case Kind::Slider:
    case Kind::Angle: return control<PropertyForm>(w)->values().number("value");
    case Kind::Number: return control<QDoubleSpinBox>(w)->value();
    case Kind::Choice: return control<QComboBox>(w)->currentIndex();
    case Kind::List: return static_cast<QListWidget*>(w)->currentRow();
    case Kind::Tree: {
        QTreeWidgetItem* current = static_cast<QTreeWidget*>(w)->currentItem();
        return current ? treeItems().value(w).indexOf(current) : -1;
    }
    case Kind::Progress: return static_cast<QProgressBar*>(w)->value() / 1000.0;
    default: return 0;
    }
}

void setWidgetValue(zen_widget* h, double value) {
    QWidget* w = live(h);
    if (!w) {
        return;
    }
    Silent silent(w);
    switch (kindOf(w)) {
    case Kind::Toggle: static_cast<QCheckBox*>(w)->setChecked(value != 0); break;
    case Kind::Slider:
    case Kind::Angle: control<PropertyForm>(w)->setNumber(QStringLiteral("value"), value); break;
    case Kind::Number: control<QDoubleSpinBox>(w)->setValue(value); break;
    case Kind::Choice: control<QComboBox>(w)->setCurrentIndex(int(value)); break;
    case Kind::List: static_cast<QListWidget*>(w)->setCurrentRow(int(value)); break;
    case Kind::Tree: {
        const auto& list = treeItems().value(w);
        const int i = int(value);
        static_cast<QTreeWidget*>(w)->setCurrentItem(i >= 0 && i < list.size() ? list[i] : nullptr);
        break;
    }
    case Kind::Progress:
        static_cast<QProgressBar*>(w)->setValue(int(std::lround(std::clamp(value, 0.0, 1.0) * 1000)));
        break;
    default: break;
    }
}

zen_point widgetPoint(zen_widget* h) {
    QWidget* w = live(h);
    if (!w || kindOf(w) != Kind::Pan) {
        return {};
    }
    const core::PointF p = control<PropertyForm>(w)->values().point("value");
    return {p.x, p.y};
}

void setWidgetPoint(zen_widget* h, zen_point point) {
    QWidget* w = live(h);
    if (w && kindOf(w) == Kind::Pan) {
        core::PropertyValues values = control<PropertyForm>(w)->values();
        values.setPoint("value", {std::clamp(point.x, -1.0, 1.0), std::clamp(point.y, -1.0, 1.0)});
        rebuildForm(w, std::move(values));
    }
}

zen_color widgetColor(zen_widget* h) {
    QWidget* w = live(h);
    if (!w || kindOf(w) != Kind::Color) {
        return {};
    }
    const core::ColorBgra c = control<PropertyForm>(w)->values().color("value");
    return {c.b, c.g, c.r, c.a};
}

void setWidgetColor(zen_widget* h, zen_color color) {
    QWidget* w = live(h);
    if (w && kindOf(w) == Kind::Color) {
        core::PropertyValues values = control<PropertyForm>(w)->values();
        values.setColor("value", {color.b, color.g, color.r, color.a});
        rebuildForm(w, std::move(values));
    }
}

const char* widgetText(zen_widget* h) {
    thread_local QByteArray text;
    QWidget* w = live(h);
    text.clear();
    if (w) {
        switch (kindOf(w)) {
        case Kind::Text: text = static_cast<QLabel*>(w)->text().toUtf8(); break;
        case Kind::Button: text = static_cast<QPushButton*>(w)->text().toUtf8(); break;
        case Kind::Toggle: text = static_cast<QCheckBox*>(w)->text().toUtf8(); break;
        case Kind::TextField: text = control<QLineEdit>(w)->text().toUtf8(); break;
        case Kind::Group: text = control<QLabel>(w)->text().toUtf8(); break;
        default: break;
        }
    }
    return text.constData();
}

void setWidgetText(zen_widget* h, const char* value) {
    QWidget* w = live(h);
    if (!w) {
        return;
    }
    Silent silent(w);
    switch (kindOf(w)) {
    case Kind::Text: static_cast<QLabel*>(w)->setText(str(value)); break;
    case Kind::Button: static_cast<QPushButton*>(w)->setText(str(value)); break;
    case Kind::Toggle: static_cast<QCheckBox*>(w)->setText(str(value)); break;
    case Kind::TextField: control<QLineEdit>(w)->setText(str(value)); break;
    case Kind::Group: control<QLabel>(w)->setText(str(value)); break;
    default: break;
    }
}

void setWidgetItems(zen_widget* h, const char* const* list, uint32_t count) {
    QWidget* w = live(h);
    if (!w) {
        return;
    }
    Silent silent(w);
    if (kindOf(w) == Kind::Choice) {
        control<QComboBox>(w)->clear();
        control<QComboBox>(w)->addItems(items(list, count));
    } else if (kindOf(w) == Kind::List) {
        static_cast<QListWidget*>(w)->clear();
        static_cast<QListWidget*>(w)->addItems(items(list, count));
    }
}

int32_t addTreeItem(zen_widget* h, int32_t parent, const char* text) {
    QWidget* w = live(h);
    if (!w || kindOf(w) != Kind::Tree) {
        return -1;
    }
    auto& list = treeItems()[w];
    QTreeWidgetItem* item = nullptr;
    if (parent >= 0 && parent < list.size()) {
        item = new QTreeWidgetItem(list[parent], QStringList{str(text)});
        list[parent]->setExpanded(true);
    } else {
        item = new QTreeWidgetItem(static_cast<QTreeWidget*>(w), QStringList{str(text)});
    }
    list.push_back(item);
    return int32_t(list.size() - 1);
}

void setWidgetImage(zen_widget* h, const zen_bitmap* image) {
    QWidget* w = live(h);
    if (w && kindOf(w) == Kind::Image) {
        static_cast<ImageBlock*>(w)->setImage(imageOf(image));
    }
}

void setWidgetEnabled(zen_widget* h, int32_t enabled) {
    if (QWidget* w = live(h)) {
        w->setEnabled(enabled != 0);
    }
}

void setWidgetVisible(zen_widget* h, int32_t visible) {
    if (QWidget* w = live(h)) {
        w->setVisible(visible != 0);
    }
}

void setWidgetTooltip(zen_widget* h, const char* text) {
    if (QWidget* w = live(h)) {
        w->setToolTip(str(text));
    }
}

void setWidgetName(zen_widget* h, const char* name) {
    if (QWidget* w = live(h)) {
        w->setObjectName(str(name));
        w->setAccessibleName(str(name));
    }
}

void updateWidget(zen_widget* h) {
    if (QWidget* w = live(h)) {
        w->update();
    }
}

// --- Drawing ------------------------------------------------------------------------------------

QPainter* painterOf(zen_painter* p) { return reinterpret_cast<QPainter*>(p); }

zen_color themeColor(zen_theme_role role) {
    using C = tokens::ThemeColors;
    Theme::ColorToken token = &C::bgPanel;
    switch (role) {
    case ZEN_THEME_BACKGROUND: token = &C::bgPanel; break;
    case ZEN_THEME_SURFACE: token = &C::bgControl; break;
    case ZEN_THEME_TEXT: token = &C::textPrimary; break;
    case ZEN_THEME_SECONDARY_TEXT: token = &C::textSecondary; break;
    case ZEN_THEME_BORDER: token = &C::borderControl; break;
    case ZEN_THEME_ACCENT: token = &C::accent; break;
    }
    return toZen(Theme::color(token));
}

void drawSize(zen_painter* p, double* width, double* height) {
    const QPaintDevice* device = p ? painterOf(p)->device() : nullptr;
    if (width) {
        *width = device ? device->width() : 0;
    }
    if (height) {
        *height = device ? device->height() : 0;
    }
}

void drawLine(zen_painter* p, double x0, double y0, double x1, double y1, zen_color color, double width) {
    if (p) {
        painterOf(p)->setPen(QPen(toQt(color), std::max(0.0, width), Qt::SolidLine, Qt::RoundCap));
        painterOf(p)->drawLine(QPointF(x0, y0), QPointF(x1, y1));
    }
}

void shape(zen_painter* p, QRectF rect, zen_color color, int32_t filled, bool ellipse) {
    if (!p) {
        return;
    }
    QPainter* painter = painterOf(p);
    painter->setPen(filled ? QPen(Qt::NoPen) : QPen(toQt(color), 1));
    painter->setBrush(filled ? QBrush(toQt(color)) : QBrush(Qt::NoBrush));
    if (!filled) {
        rect.adjust(0.5, 0.5, -0.5, -0.5); // crisp 1-pixel lines
    }
    ellipse ? painter->drawEllipse(rect) : painter->drawRect(rect);
}

void drawRect(zen_painter* p, double x, double y, double w, double h, zen_color color, int32_t filled) {
    shape(p, QRectF(x, y, w, h), color, filled, false);
}

void drawEllipse(zen_painter* p, double x, double y, double w, double h, zen_color color, int32_t filled) {
    shape(p, QRectF(x, y, w, h), color, filled, true);
}

void drawText(zen_painter* p, double x, double y, const char* text, zen_color color) {
    if (p && text) {
        QPainter* painter = painterOf(p);
        painter->setFont(Theme::font(tokens::font::sizeBody));
        painter->setPen(toQt(color));
        painter->drawText(QPointF(x, y + painter->fontMetrics().ascent()), QString::fromUtf8(text));
    }
}

void drawBitmap(zen_painter* p, double x, double y, double w, double h, const zen_bitmap* image) {
    if (p) {
        const QImage img = imageOf(image);
        if (!img.isNull()) {
            painterOf(p)->drawImage(QRectF(x, y, w, h), img);
        }
    }
}

// --- Dialogs ------------------------------------------------------------------------------------

void closeDialog(zen_widget* h, int32_t ok) {
    if (QWidget* w = live(h)) {
        if (auto* dialog = qobject_cast<QDialog*>(w->window())) {
            dialog->done(ok ? QDialog::Accepted : QDialog::Rejected);
        }
    }
}

} // namespace

QWidget* buildPluginContent(zen_build_fn build, void* user, QWidget* parent) {
    QWidget* root = box(false);
    root->setParent(parent);
    root->setObjectName(QStringLiteral("pluginContent"));
    zen_widget* h = handle(root, Kind::Column);
    if (build) {
        build(user, h);
    }
    static_cast<QBoxLayout*>(root->layout())->addStretch(1);
    return root;
}

int runPluginDialog(QWidget* parent, const QString& title, zen_build_fn build, void* user, const QString& ok) {
    ModernDialog dialog(title, parent);
    dialog.setObjectName(QStringLiteral("pluginDialog"));
    dialog.setMinimumWidth(380);
    dialog.contentLayout()->addWidget(buildPluginContent(build, user, &dialog));
    dialog.addButton(ok.isEmpty() ? tx("OK") : ok, true, QDialog::Accepted);
    dialog.addButton(tx("Cancel"), false, QDialog::Rejected);
    return dialog.exec() == QDialog::Accepted ? 1 : 0;
}

void fillPluginUi(zen_host_table& t) {
    t.zen_close_dialog = closeDialog;
    t.zen_ui_row = uiRow;
    t.zen_ui_column = uiColumn;
    t.zen_ui_grid = uiGrid;
    t.zen_ui_group = uiGroup;
    t.zen_ui_tabs = uiTabs;
    t.zen_ui_tab = uiTab;
    t.zen_ui_text = uiText;
    t.zen_ui_button = uiButton;
    t.zen_ui_toggle = uiToggle;
    t.zen_ui_slider = uiSlider;
    t.zen_ui_number = uiNumber;
    t.zen_ui_text_field = uiTextField;
    t.zen_ui_choice = uiChoice;
    t.zen_ui_color = uiColor;
    t.zen_ui_angle = uiAngle;
    t.zen_ui_pan = uiPan;
    t.zen_ui_list = uiList;
    t.zen_ui_tree = uiTree;
    t.zen_ui_image = uiImage;
    t.zen_ui_progress = uiProgress;
    t.zen_ui_canvas = uiCanvas;
    t.zen_widget_value = widgetValue;
    t.zen_widget_set_value = setWidgetValue;
    t.zen_widget_point = widgetPoint;
    t.zen_widget_set_point = setWidgetPoint;
    t.zen_widget_color = widgetColor;
    t.zen_widget_set_color = setWidgetColor;
    t.zen_widget_text = widgetText;
    t.zen_widget_set_text = setWidgetText;
    t.zen_widget_set_items = setWidgetItems;
    t.zen_widget_add_item = addTreeItem;
    t.zen_widget_set_image = setWidgetImage;
    t.zen_widget_set_enabled = setWidgetEnabled;
    t.zen_widget_set_visible = setWidgetVisible;
    t.zen_widget_set_tooltip = setWidgetTooltip;
    t.zen_widget_set_name = setWidgetName;
    t.zen_widget_update = updateWidget;
    t.zen_theme_color = themeColor;
    t.zen_draw_size = drawSize;
    t.zen_draw_line = drawLine;
    t.zen_draw_rect = drawRect;
    t.zen_draw_ellipse = drawEllipse;
    t.zen_draw_text = drawText;
    t.zen_draw_bitmap = drawBitmap;
}

} // namespace zen::ui
