// SPDX-License-Identifier: GPL-3.0-or-later
#include <zen/ui/Panels.h>

#include <zen/ui/ColorEditor.h>
#include <zen/ui/Dialogs.h>

#include <zen/ui/ActionCatalog.h>
#include <zen/ui/LineIcon.h>
#include <zen/ui/Theme.h>
#include <zen/ui/Widgets.h>
#include <zen/ui/Translate.h>

#include <QAction>
#include <QButtonGroup>
#include <QGraphicsOpacityEffect>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QMouseEvent>
#include <QCursor>
#include <QMoveEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPropertyAnimation>
#include <QScreen>
#include <QScrollArea>
#include <QVBoxLayout>
#include <QWindow>

#include <algorithm>
#include <cmath>

namespace zen::ui {

using tokens::ThemeColors;
namespace m = tokens::metrics;

namespace {

constexpr qreal kFadedOpacity = 0.75; // measure against the original ⚠︎
constexpr int kFadeDelayMs = 500;     // measure against the original ⚠︎
bool g_translucency = true;
bool g_animations = true;

QColor themed(Theme::ColorToken token) { return Theme::color(token); }

} // namespace

// --- FloatingPanel ----------------------------------------------------------------------------

FloatingPanel::FloatingPanel(const QString& title, QWidget* parent)
    : QWidget(parent), m_title(title), m_body(new QVBoxLayout), m_effect(new QGraphicsOpacityEffect(this)),
      m_animation(new QPropertyAnimation(m_effect, "opacity", this)),
      m_windowFade(new QPropertyAnimation(this, "windowOpacity", this)), m_dock(parent) {
    setAttribute(Qt::WA_StyledBackground, false);
    setAccessibleName(title); // screen readers announce the panel by name
    setAttribute(Qt::WA_Hover);
    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(0, headerHeight(), 0, 0);
    root->setSpacing(0);
    root->addLayout(m_body);
    m_body->setContentsMargins(6, 0, 6, 6);
    m_body->setSpacing(0);

    m_close = new IconButton(QStringLiteral("close"), IconButton::Variant::Ghost, this);
    m_close->setObjectName(QStringLiteral("panelClose"));
    m_close->setButtonSize(24);
    m_close->setIconSize(14);
    m_close->setToolTip(tx("Close"));
    connect(m_close, &QAbstractButton::clicked, this, &FloatingPanel::closeRequested);
    // DEVIATION: The original lets the panels float freely; here they are docked in place and
    // only detached via the pin (requested during testing; this way they move with the main window).
    m_pin = new IconButton(QStringLiteral("pin"), IconButton::Variant::Ghost, this);
    m_pin->setObjectName(QStringLiteral("panelPin"));
    m_pin->setButtonSize(24);
    m_pin->setIconSize(14);
    m_pin->setCheckable(true);
    m_pin->setToolTip(tx("Detach as separate window"));
    connect(m_pin, &QAbstractButton::clicked, this, [this](bool checked) { emit detachRequested(checked); });

    m_effect->setOpacity(1.0);
    m_effect->setEnabled(false);
    setGraphicsEffect(m_effect);
    m_animation->setDuration(tokens::motion::normal);
    m_animation->setEasingCurve(QEasingCurve::OutCubic);
    connect(m_animation, &QPropertyAnimation::finished, this, [this] {
        if (m_effect->opacity() >= 0.999) {
            m_effect->setEnabled(false);
        }
    });
    m_windowFade->setDuration(tokens::motion::normal);
    m_windowFade->setEasingCurve(QEasingCurve::OutCubic);
    m_fadeTimer.setSingleShot(true);
    m_fadeTimer.setInterval(kFadeDelayMs);
    connect(&m_fadeTimer, &QTimer::timeout, this, [this] { fadeTo(kFadedOpacity); });
}

int FloatingPanel::headerHeight() const { return m::floatTitleHeight; }

void FloatingPanel::setTitleVisible(bool visible) {
    m_titleVisible = visible;
    update();
}

void FloatingPanel::setAreaInsets(const QMargins& insets) {
    if (insets == m_insets) {
        return;
    }
    m_insets = insets;
    if (!m_detached) {
        placeInParent();
    }
}

QRect FloatingPanel::area() const {
    return parentWidget() ? parentWidget()->rect().marginsRemoved(m_insets) : QRect();
}

void FloatingPanel::setAnchor(Corner corner, QPoint margin) {
    m_corner = corner;
    m_margin = margin;
    placeInParent();
}

void FloatingPanel::setDetached(bool detached) {
    if (detached == m_detached || !m_dock) {
        return;
    }
    const bool wasVisible = isVisible() || !isHidden();
    const QPoint global = mapToGlobal(QPoint(0, 0));
    m_fadeTimer.stop();
    m_animation->stop();
    m_windowFade->stop();
    m_effect->setOpacity(1.0);
    m_effect->setEnabled(false);
    m_detached = detached;
    m_pin->setChecked(detached);
    m_pin->setToolTip(detached ? tx("Dock again") : tx("Detach as separate window"));
    if (detached) {
        // Frameless tool window above the main window; does not take focus when shown, so
        // shortcuts keep reaching the canvas.
        // Translucency must be set before the window is created (ARGB visual on X11),
        // otherwise the rounded corners stay black.
        setAttribute(Qt::WA_TranslucentBackground);
        setAttribute(Qt::WA_ShowWithoutActivating);
        setParent(m_dock->window(), Qt::Tool | Qt::FramelessWindowHint);
        setWindowTitle(m_title);
        setWindowOpacity(1.0);
        move(global);
    } else {
        setParent(m_dock);
        placeInParent();
    }
    if (wasVisible) {
        show();
        raise();
    }
}

void FloatingPanel::moveEvent(QMoveEvent* event) {
    QWidget::moveEvent(event);
    if (m_detached && isVisible()) {
        emit geometryChangedByUser();
    }
}

void FloatingPanel::placeInParent() {
    if (m_detached) {
        // Adjust the size while keeping the anchor corner fixed (e.g. Colors grows upward).
        // Anchor corner by position on screen: windows near the bottom grow upward,
        // those on the right grow to the left – this keeps them visible.
        const QRect before = m_anchorGeometry.isValid() ? m_anchorGeometry : geometry();
        m_anchorGeometry = QRect();
        const QSize s = sizeHint().expandedTo(minimumSizeHint());
        const QScreen* scr = screen();
        const QRect area = scr ? scr->availableGeometry() : before;
        const bool right = before.center().x() > area.center().x();
        const bool bottom = before.center().y() > area.center().y();
        resize(s);
        move(right ? before.right() + 1 - s.width() : before.left(),
             bottom ? before.bottom() + 1 - s.height() : before.top());
        return;
    }
    if (!parentWidget()) {
        return;
    }
    const QRect a = area();
    const QSize s = sizeHint().expandedTo(minimumSizeHint());
    resize(s);
    const bool right = m_corner == Corner::TopRight || m_corner == Corner::BottomRight;
    const bool bottom = m_corner == Corner::BottomLeft || m_corner == Corner::BottomRight;
    int x = right ? a.right() + 1 - s.width() - m_margin.x() : a.left() + m_margin.x();
    int y = bottom ? a.bottom() + 1 - s.height() - m_margin.y() : a.top() + m_margin.y();
    x = std::clamp(x, a.left(), std::max(a.left(), a.right() + 1 - s.width()));
    y = std::clamp(y, a.top(), std::max(a.top(), a.bottom() + 1 - s.height()));
    move(x, y);
}

void FloatingPanel::resizeEvent(QResizeEvent* event) {
    QWidget::resizeEvent(event);
    m_close->move(width() - m_close->width() - 8, (m::floatTitleHeight - m_close->height()) / 2);
    m_pin->move(m_close->x() - m_pin->width() - 2, m_close->y());
}

void FloatingPanel::paintEvent(QPaintEvent* /*event*/) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QRectF r = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);
    QColor bg = themed(&ThemeColors::bgPanel);
    bg.setAlphaF(g_translucency ? Theme::panelOpacity() : 1.0);
    p.setPen(QPen(themed(&ThemeColors::borderSubtle), 1));
    p.setBrush(bg);
    p.drawRoundedRect(r, m::floatRadius, m::floatRadius);
    if (m_titleVisible) {
        p.setFont(Theme::font(tokens::font::sizeTitle, tokens::font::weightSemibold));
        p.setPen(themed(&ThemeColors::textPrimary));
        p.drawText(QRectF(14, 0, width() - 80, m::floatTitleHeight), Qt::AlignVCenter | Qt::AlignLeft, m_title);
    }
}

void FloatingPanel::mousePressEvent(QMouseEvent* event) {
    // When docked the panel stays in place; it can only be dragged when detached.
    if (event->button() == Qt::LeftButton && event->position().y() < headerHeight() && m_detached) {
        {
            // The system moves the window (works on Wayland too).
            if (QWindow* handle = windowHandle(); handle && handle->startSystemMove()) {
                event->accept();
                return;
            }
        }
        m_dragging = true;
        m_dragOffset = event->position().toPoint();
        raise();
        event->accept();
        return;
    }
    QWidget::mousePressEvent(event);
}

void FloatingPanel::mouseMoveEvent(QMouseEvent* event) {
    if (m_dragging && m_detached) {
        move(event->globalPosition().toPoint() - m_dragOffset);
        return;
    }
    if (!m_dragging || !parentWidget()) {
        QWidget::mouseMoveEvent(event);
        return;
    }
    const QRect a = area();
    QPoint pos = mapToParent(event->position().toPoint()) - m_dragOffset;
    pos.setX(std::clamp(pos.x(), a.left(), std::max(a.left(), a.right() + 1 - width())));
    pos.setY(std::clamp(pos.y(), a.top(), std::max(a.top(), a.bottom() + 1 - height())));
    move(pos);
    emit geometryChangedByUser();
}

void FloatingPanel::mouseReleaseEvent(QMouseEvent* event) {
    if (m_dragging && m_detached) {
        m_dragging = false;
        emit geometryChangedByUser();
        return;
    }
    if (!m_dragging || !parentWidget()) {
        QWidget::mouseReleaseEvent(event);
        return;
    }
    m_dragging = false;
    // New anchor corner: the workspace corner closest to the panel's center.
    const QRect a = area();
    const bool right = geometry().center().x() > a.center().x();
    const bool bottom = geometry().center().y() > a.center().y();
    m_corner = right ? (bottom ? Corner::BottomRight : Corner::TopRight)
                     : (bottom ? Corner::BottomLeft : Corner::TopLeft);
    m_margin = {right ? a.right() - geometry().right() : x() - a.left(),
                bottom ? a.bottom() - geometry().bottom() : y() - a.top()};
    emit geometryChangedByUser();
}

void FloatingPanel::enterEvent(QEnterEvent* event) {
    m_fadeTimer.stop();
    fadeTo(1.0);
    QWidget::enterEvent(event);
}

void FloatingPanel::leaveEvent(QEvent* event) {
    m_fadeTimer.start();
    QWidget::leaveEvent(event);
}

void FloatingPanel::setTranslucencyEnabled(bool enabled) { g_translucency = enabled; }
void FloatingPanel::setAnimationsEnabled(bool enabled) { g_animations = enabled; }
bool FloatingPanel::translucencyEnabled() { return g_translucency; }

void FloatingPanel::fadeTo(qreal opacity) {
    if (!g_translucency) {
        opacity = 1.0;
    }
    const int duration = g_animations ? tokens::motion::normal : 0;
    m_animation->setDuration(duration);
    m_windowFade->setDuration(duration);
    if (m_detached) {
        // Graphics effects do not work on windows; window opacity needs a compositor
        // (no effect on Wayland).
        m_windowFade->stop();
        if (std::abs(windowOpacity() - opacity) < 0.001) {
            return;
        }
        m_windowFade->setStartValue(windowOpacity());
        m_windowFade->setEndValue(opacity);
        m_windowFade->start();
        return;
    }
    m_animation->stop();
    if (std::abs(m_effect->opacity() - opacity) < 0.001) {
        return;
    }
    m_effect->setEnabled(true);
    m_animation->setStartValue(m_effect->opacity());
    m_animation->setEndValue(opacity);
    m_animation->start();
}

// --- ToolsPanel -------------------------------------------------------------------------------

ToolsPanel::ToolsPanel(const tools::ToolRegistry& registry, QWidget* parent)
    : FloatingPanel(tx("Tools"), parent), m_group(new QButtonGroup(this)) {
    setTitleVisible(false); // narrow: pin and close only, at the same place as in the other windows
    auto* grid = new QGridLayout;
    grid->setSpacing(4);
    grid->setContentsMargins(4, 0, 4, 4);
    int i = 0;
    for (const tools::ToolInfo& info : tools::toolCatalog()) {
        auto* b = new IconButton(QString::fromStdString(info.iconName), IconButton::Variant::Tool, this);
        const QString id = QString::fromStdString(info.id);
        const bool implemented = registry.byId(info.id) != nullptr;
        b->setCheckable(true);
        b->setEnabled(implemented);
        b->setObjectName(id);
        b->setAccessibleName(tx(info.name, "tool"));
        b->setToolTip(QStringLiteral("%1 · %2%3")
                          .arg(tx(info.name, "tool"))
                          .arg(QChar::fromLatin1(info.shortcutKey))
                          .arg(implemented ? QString() : tx(" (in progress)")));
        m_group->addButton(b);
        grid->addWidget(b, i / 2, i % 2);
        connect(b, &QAbstractButton::clicked, this, [this, id] { emit toolRequested(id); });
        ++i;
    }
    bodyLayout()->addLayout(grid);
}

void ToolsPanel::setCurrentTool(const QString& id) {
    for (QAbstractButton* b : m_group->buttons()) {
        if (b->objectName() == id) {
            b->setChecked(true);
        }
    }
}

// --- HistoryPanel -----------------------------------------------------------------------------

class HistoryList : public QWidget {
public:
    static constexpr int kRowHeight = 32;
    static constexpr int kVisibleRows = 7;

    explicit HistoryList(HistoryPanel* panel) : QWidget(panel), m_panel(panel) {
        setMouseTracking(true);
        setAttribute(Qt::WA_Hover);
    }

    void setDocument(const core::Document* document) {
        m_document = document;
        update();
    }

    [[nodiscard]] QSize sizeHint() const override { return {248, kRowHeight * kVisibleRows}; }

protected:
    void paintEvent(QPaintEvent* /*event*/) override {
        if (!m_document) {
            return;
        }
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        const core::History& h = m_document->history();
        const int rows = h.count() + 1;
        // With many entries show the last ones, so the current position stays visible.
        const int first = std::max(0, std::min(rows - kVisibleRows, h.position() - kVisibleRows + 2));
        for (int row = first; row < rows && row - first < kVisibleRows; ++row) {
            const QRectF r(0, (row - first) * kRowHeight, width(), kRowHeight - 2);
            const bool current = row == h.position();
            const bool redo = row > h.position();
            if (current) {
                p.setPen(Qt::NoPen);
                p.setBrush(themed(&ThemeColors::bgSelected));
                p.drawRoundedRect(r, m::buttonRadius, m::buttonRadius);
            } else if (row == m_hoverRow) {
                p.setPen(Qt::NoPen);
                p.setBrush(themed(&ThemeColors::bgControlHover));
                p.drawRoundedRect(r, m::buttonRadius, m::buttonRadius);
            }
            const QString icon = QString::fromStdString(row == 0 ? h.baseIconName() : h.item(row - 1).iconName());
            const QString name = tx(row == 0 ? h.baseName() : h.item(row - 1).name(), "history");
            const QColor color = current ? themed(&ThemeColors::accentFg)
                                 : redo  ? themed(&ThemeColors::textDisabled)
                                         : themed(&ThemeColors::textPrimary);
            paintIcon(p, icon, QRectF(10, r.top() + 7, 16, 16),
                      current ? color : (redo ? color : themed(&ThemeColors::icon)));
            p.setFont(Theme::font(tokens::font::sizeBody,
                                  current ? tokens::font::weightMedium : tokens::font::weightRegular));
            p.setPen(color);
            p.drawText(QRectF(36, r.top(), width() - 40, r.height()), Qt::AlignVCenter | Qt::AlignLeft, name);
        }
        m_firstRow = first;
    }

    void mouseMoveEvent(QMouseEvent* event) override {
        const int row = m_firstRow + int(event->position().y()) / kRowHeight;
        if (row != m_hoverRow) {
            m_hoverRow = row;
            update();
        }
    }

    void leaveEvent(QEvent* /*event*/) override {
        m_hoverRow = -1;
        update();
    }

    void mousePressEvent(QMouseEvent* event) override {
        if (!m_document || event->button() != Qt::LeftButton) {
            return;
        }
        const int row = m_firstRow + int(event->position().y()) / kRowHeight;
        if (row <= m_document->history().count()) {
            emit m_panel->positionRequested(row);
        }
    }

private:
    HistoryPanel* m_panel;
    const core::Document* m_document = nullptr;
    int m_hoverRow = -1;
    mutable int m_firstRow = 0;
};

HistoryPanel::HistoryPanel(ActionCatalog& actions, QWidget* parent)
    : FloatingPanel(tx("History"), parent), m_list(new HistoryList(this)),
      m_first(new IconButton(QStringLiteral("first"))), m_last(new IconButton(QStringLiteral("last"))) {
    bodyLayout()->addWidget(m_list);
    auto* buttons = new QHBoxLayout;
    buttons->setContentsMargins(2, 6, 2, 0);
    buttons->setSpacing(4);
    auto* undo = new IconButton(QStringLiteral("undo"));
    auto* redo = new IconButton(QStringLiteral("redo"));
    undo->setAction(actions.action(QStringLiteral("EDIT-01")));
    redo->setAction(actions.action(QStringLiteral("EDIT-02")));
    m_first->setToolTip(tx("Go to Start"));
    m_last->setToolTip(tx("Go to End"));
    for (IconButton* b : {m_first, undo, redo, m_last}) {
        b->setButtonSize(30);
        b->setIconSize(16);
        buttons->addWidget(b);
    }
    buttons->addStretch();
    bodyLayout()->addLayout(buttons);
    connect(m_first, &QAbstractButton::clicked, this, [this] { emit positionRequested(0); });
    connect(m_last, &QAbstractButton::clicked, this, [this] {
        if (m_document) {
            emit positionRequested(m_document->history().count());
        }
    });
}

void HistoryPanel::setDocument(core::Document* document) {
    m_document = document;
    m_list->setDocument(document);
    refresh();
}

void HistoryPanel::refresh() {
    m_list->update();
    const bool hasDoc = m_document != nullptr;
    m_first->setEnabled(hasDoc && m_document->history().canUndo());
    m_last->setEnabled(hasDoc && m_document->history().canRedo());
}

// --- LayersPanel ------------------------------------------------------------------------------

class LayerList : public QWidget {
public:
    static constexpr int kRowHeight = 52;

    explicit LayerList(QWidget* parent) : QWidget(parent) {
        setObjectName(QStringLiteral("layerList"));
        setAttribute(Qt::WA_Hover);
        setMouseTracking(true);
    }

    std::function<void(int)> onActivate;
    std::function<void(int)> onToggleVisibility;
    std::function<void(int)> onProperties;

    void setDocument(const core::Document* document) {
        m_document = document;
        rebuildThumbnails();
    }
    [[nodiscard]] const core::Document* document() const { return m_document; }

    void rebuildThumbnails() {
        m_thumbnails.clear();
        if (m_document) {
            for (int i = 0; i < m_document->layerCount(); ++i) {
                m_thumbnails.append(thumbnail(m_document->layer(i).surface));
            }
        }
        // The scroll area fits the widget to the visible area; without a minimum height it would
        // squeeze the list instead of scrolling.
        setMinimumHeight(sizeHint().height());
        updateGeometry();
        update();
    }

    [[nodiscard]] QSize sizeHint() const override {
        const int rows = m_document ? std::max(1, m_document->layerCount()) : 1;
        return {248, rows * kRowHeight};
    }

    /// Layer index of the row under `y`, or −1.
    [[nodiscard]] int indexAt(int y) const {
        if (!m_document || y < 0) {
            return -1;
        }
        const int row = y / kRowHeight;
        const int count = m_document->layerCount();
        return row < count ? count - 1 - row : -1;
    }

    [[nodiscard]] QRect eyeRect(int index) const {
        const int row = m_document->layerCount() - 1 - index;
        return {width() - 40, row * kRowHeight + 7, 32, 34};
    }

protected:
    void mousePressEvent(QMouseEvent* event) override {
        const int index = indexAt(int(event->position().y()));
        if (index < 0 || event->button() != Qt::LeftButton) {
            return;
        }
        if (eyeRect(index).contains(event->position().toPoint())) {
            if (onToggleVisibility) {
                onToggleVisibility(index);
            }
            return;
        }
        if (onActivate) {
            onActivate(index);
        }
    }

    void mouseDoubleClickEvent(QMouseEvent* event) override {
        const int index = indexAt(int(event->position().y()));
        if (index >= 0 && !eyeRect(index).contains(event->position().toPoint()) && onProperties) {
            onProperties(index);
        }
    }

    void mouseMoveEvent(QMouseEvent* event) override {
        setHover(indexAt(int(event->position().y())));
    }

    void leaveEvent(QEvent* /*event*/) override { setHover(-1); }

    /// Scrolling moves the list under a resting mouse: the hovered row follows the mouse.
    void moveEvent(QMoveEvent* event) override {
        QWidget::moveEvent(event);
        updateHoverFromCursor();
    }

    void updateHoverFromCursor() {
        const QWidget* viewport = parentWidget();
        int hover = -1;
        if (viewport && viewport->rect().contains(viewport->mapFromGlobal(QCursor::pos())) && isVisible()) {
            hover = indexAt(mapFromGlobal(QCursor::pos()).y());
        }
        setHover(hover);
    }

    void setHover(int index) {
        if (index != m_hover) {
            m_hover = index;
            setProperty("hoveredLayer", index); // for tests
            update();
        }
    }


    void paintEvent(QPaintEvent* /*event*/) override {
        if (!m_document) {
            return;
        }
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        const int count = m_document->layerCount();
        for (int row = 0; row < count; ++row) {
            const int index = count - 1 - row; // top layer first
            const core::Layer& layer = m_document->layer(index);
            const QRectF r(0, row * kRowHeight, width(), kRowHeight - 4);
            if (index == m_document->activeLayerIndex() || index == m_hover) {
                p.setPen(Qt::NoPen);
                p.setBrush(themed(index == m_document->activeLayerIndex() ? &ThemeColors::bgSelected
                                                                          : &ThemeColors::bgControlHover));
                p.drawRoundedRect(r, m::buttonRadius, m::buttonRadius);
            }
            const QRectF thumbRect(8, r.top() + 7, 46, 34);
            QPainterPath clip;
            clip.addRoundedRect(thumbRect, 5, 5);
            p.save();
            p.setClipPath(clip);
            drawChecker(p, thumbRect);
            if (index < m_thumbnails.size()) {
                const QImage& img = m_thumbnails[index];
                const QSizeF s = QSizeF(img.size()).scaled(thumbRect.size(), Qt::KeepAspectRatio);
                p.drawImage(QRectF(thumbRect.center() - QPointF(s.width(), s.height()) / 2, s), img);
            }
            p.restore();
            p.setPen(QPen(themed(&ThemeColors::borderSubtle), 1));
            p.setBrush(Qt::NoBrush);
            p.drawRoundedRect(thumbRect, 5, 5);

            p.setFont(Theme::font(tokens::font::sizeBody, tokens::font::weightMedium));
            p.setPen(themed(layer.visible ? &ThemeColors::textPrimary : &ThemeColors::textDisabled));
            p.drawText(QRectF(66, r.top() + 6, width() - 110, 20), Qt::AlignVCenter | Qt::AlignLeft,
                       QString::fromStdString(layer.name));
            p.setFont(Theme::font(tokens::font::sizeCaption));
            p.setPen(themed(&ThemeColors::textSecondary));
            const int percent = int(std::lround(layer.opacity * 100.0 / 255.0));
            p.drawText(QRectF(66, r.top() + 25, width() - 110, 16), Qt::AlignVCenter | Qt::AlignLeft,
                       QStringLiteral("%1 · %2 %").arg(tx(core::blendModeName(layer.blendMode), "blend mode"))
                           .arg(percent));
            paintIcon(p, QStringLiteral("eye"), QRectF(width() - 32, r.top() + 15, 16, 16),
                      themed(layer.visible ? &ThemeColors::textSecondary : &ThemeColors::textDisabled));
        }
    }

private:
    static void drawChecker(QPainter& p, const QRectF& r) {
        p.fillRect(r, Theme::color(&ThemeColors::checkerA));
        for (int y = 0; y < r.height(); y += 4) {
            for (int x = (y / 4) % 2 * 4; x < r.width(); x += 8) {
                p.fillRect(QRectF(r.left() + x, r.top() + y, 4, 4), Theme::color(&ThemeColors::checkerB));
            }
        }
    }

    static QImage thumbnail(const core::TiledSurface& surface) {
        const QSize size = QSize(surface.width(), surface.height()).scaled(92, 68, Qt::KeepAspectRatio);
        QImage img(std::max(1, size.width()), std::max(1, size.height()), QImage::Format_ARGB32);
        for (int y = 0; y < img.height(); ++y) {
            auto* line = reinterpret_cast<core::ColorBgra*>(img.scanLine(y));
            const int sy = std::min(surface.height() - 1, int((y + 0.5) * surface.height() / img.height()));
            for (int x = 0; x < img.width(); ++x) {
                const int sx = std::min(surface.width() - 1, int((x + 0.5) * surface.width() / img.width()));
                line[x] = surface.pixel(sx, sy);
            }
        }
        return img;
    }

    const core::Document* m_document = nullptr;
    QVector<QImage> m_thumbnails;
    int m_hover = -1;
};

LayersPanel::LayersPanel(ActionCatalog& actions, QWidget* parent)
    : FloatingPanel(tx("Layers"), parent), m_list(new LayerList(this)), m_scroll(new QScrollArea(this)) {
    // Always three layers high, from the fourth on the list scrolls: the panel does not jump and no
    // layer ever sits behind the buttons.
    m_scroll->setWidget(m_list);
    m_scroll->setWidgetResizable(true);
    m_scroll->setFrameShape(QFrame::NoFrame);
    m_scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_scroll->viewport()->setAutoFillBackground(false);
    m_scroll->setStyleSheet(QStringLiteral("QScrollArea { background: transparent; }"));
    m_list->setAutoFillBackground(false);
    bodyLayout()->addWidget(m_scroll);
    m_list->onActivate = [this](int i) { emit layerActivated(i); };
    m_list->onToggleVisibility = [this](int i) { emit visibilityToggled(i); };
    m_list->onProperties = [this](int i) { emit propertiesRequested(i); };
    auto* buttons = new QHBoxLayout;
    buttons->setContentsMargins(2, 6, 2, 0);
    buttons->setSpacing(4);
    for (const char* id : {"LAY-01", "LAY-02", "LAY-03", "LAY-04", "LAY-10", "LAY-11", "LAY-09"}) {
        auto* b = new IconButton(QString(), IconButton::Variant::Ghost, this);
        QAction* a = actions.action(QString::fromLatin1(id));
        const auto spec = std::ranges::find_if(ActionCatalog::actionSpecs(),
                                               [&](const ActionSpec& s) { return s.id == QLatin1String(id); });
        b->setIconName(spec->icon);
        b->setAction(a);
        b->setButtonSize(30);
        b->setIconSize(16);
        buttons->addWidget(b);
    }
    buttons->addStretch();
    bodyLayout()->addLayout(buttons);
    m_thumbnailTimer.setSingleShot(true);
    m_thumbnailTimer.setInterval(150);
    connect(&m_thumbnailTimer, &QTimer::timeout, this, [this] { m_list->rebuildThumbnails(); });
}

void LayersPanel::setDocument(core::Document* document) {
    m_list->setDocument(document);
    refresh();
}

void LayersPanel::refresh() {
    rememberGeometry(); // undocked: grow from the correct edge
    m_list->rebuildThumbnails();
    m_scroll->setFixedHeight(kVisibleLayers * LayerList::kRowHeight);
    m_scroll->setFixedWidth(m_list->sizeHint().width() + 10); // always keep room for the scroll bar
    if (layout()) {
        layout()->activate(); // otherwise placeInParent uses the old list height
    }
    // Bring the active layer into view, but only when it, the layer count or the image changed;
    // otherwise keep the scroll position the user chose.
    const core::Document* doc = m_list->document();
    const int active = doc ? doc->activeLayerIndex() : -1;
    const int count = doc ? doc->layerCount() : -1;
    if (doc && (doc != m_shownDocument || active != m_shownActive || count != m_shownCount)) {
        const int row = count - 1 - active;
        m_scroll->ensureVisible(0, row * LayerList::kRowHeight + LayerList::kRowHeight / 2, 0, LayerList::kRowHeight);
    }
    m_shownDocument = doc;
    m_shownActive = active;
    m_shownCount = count;
    placeInParent();
}

void LayersPanel::scheduleThumbnailUpdate() { m_thumbnailTimer.start(); }

// --- ColorsPanel ------------------------------------------------------------------------------

QVector<QColor> defaultPalette() {
    QVector<QColor> colors;
    for (int i = 0; i < 16; ++i) {
        const int v = int(std::lround(255.0 * i / 15));
        colors.append(QColor(v, v, v));
    }
    const std::pair<double, double> rows[] = {{0.85, 0.95}, {0.5, 1.0}, {0.85, 0.7}, {0.25, 1.0}, {0.8, 0.45}};
    for (const auto& [sat, val] : rows) {
        for (int i = 0; i < 16; ++i) {
            colors.append(QColor::fromHsvF(i / 16.0, sat, val));
        }
    }
    return colors;
}

/// Primary and secondary color, swap, reset and "More/Less".
class SwatchPair : public QWidget {
public:
    explicit SwatchPair(ColorsPanel* panel) : QWidget(panel), m_panel(panel) {
        setFixedSize(72, 100);
        setMouseTracking(true);
    }

    QColor primary{Qt::black};
    QColor secondary{Qt::white};
    bool editPrimary = true; ///< in expanded mode: which color the editor edits
    bool expanded = false;

protected:
    static constexpr QRectF kPrimary{4, 8, 40, 40};
    static constexpr QRectF kSecondary{26, 30, 40, 40};
    /// Space around the primary color that the secondary color leaves free (ring plus a gap of
    /// the same width), so that neither the ring nor the edge disappears in the secondary color.
    static constexpr qreal kCutout = 7;
    static constexpr QRectF kSwap{46, 2, 18, 18};
    static constexpr QRectF kReset{0, 54, 22, 22};
    static constexpr QRectF kMore{0, 78, 72, 20};

    void paintEvent(QPaintEvent* /*event*/) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        // Secondary color only outside the cutout around the primary color: there the window
        // background shows.
        QPainterPath secondaryClip;
        secondaryClip.addRect(QRectF(rect()));
        QPainterPath cutout;
        cutout.addRoundedRect(kPrimary.adjusted(-kCutout, -kCutout, kCutout, kCutout), 10 + kCutout, 10 + kCutout);
        p.save();
        p.setClipPath(secondaryClip.subtracted(cutout));
        paintColorWithChecker(p, kSecondary, secondary, 10);
        paintSwatchEdge(p, kSecondary);
        p.restore();
        paintColorWithChecker(p, kPrimary, primary, 10);
        paintSwatchEdge(p, kPrimary);
        const QRectF ring = (expanded && !editPrimary) ? kSecondary : kPrimary;
        p.setPen(QPen(themed(&ThemeColors::accent), 2));
        p.setBrush(Qt::NoBrush);
        p.drawRoundedRect(ring.adjusted(-3, -3, 3, 3), 12, 12);
        paintIcon(p, QStringLiteral("swap"), kSwap.adjusted(2, 2, -2, -2), themed(&ThemeColors::textSecondary));
        paintSwatch(p, QRectF(2, 56, 11, 11), Qt::black, 3);
        paintSwatch(p, QRectF(9, 63, 11, 11), Qt::white, 3);
        // "More" / "Less" as a flat button like the others: normal text color, background on hover
        p.setFont(Theme::font(tokens::font::sizeBody, tokens::font::weightMedium));
        const QString more = expanded ? tx("Less") : tx("More");
        const int textWidth = QFontMetrics(p.font()).horizontalAdvance(more);
        const QRectF button(kMore.left(), kMore.top(), std::min(kMore.width(), 6.0 + textWidth + 4 + 14 + 6), kMore.height());
        if (m_hoverMore) {
            p.setPen(Qt::NoPen);
            p.setBrush(themed(m_pressedMore ? &ThemeColors::bgControlPressed : &ThemeColors::bgControlHover));
            p.drawRoundedRect(button, 6, 6);
        }
        const QColor color = themed(m_hoverMore ? &ThemeColors::textPrimary : &ThemeColors::textSecondary);
        p.setPen(color);
        p.drawText(button.adjusted(6, 0, 0, 0), Qt::AlignVCenter | Qt::AlignLeft, more);
        paintIcon(p, expanded ? QStringLiteral("chevronUp") : QStringLiteral("chevronDown"),
                  QRectF(button.left() + 10 + textWidth, button.top() + 3, 14, 14), color);
    }

    /// Thin edge, so that a color equal to the window background stays visible.
    static void paintSwatchEdge(QPainter& p, const QRectF& r) {
        p.setPen(QPen(themed(&ThemeColors::borderControl), 1));
        p.setBrush(Qt::NoBrush);
        p.drawRoundedRect(r.adjusted(0.5, 0.5, -0.5, -0.5), 9.5, 9.5);
    }

    void mouseMoveEvent(QMouseEvent* event) override {
        const QPointF pos = event->position();
        const bool clickable = kPrimary.contains(pos) || kSecondary.contains(pos) || kSwap.contains(pos) ||
                               kReset.contains(pos) || kMore.contains(pos);
        setCursor(clickable ? Qt::PointingHandCursor : Qt::ArrowCursor);
        QString tip;
        if (kSwap.contains(pos)) {
            tip = tx("Swap colors · X");
        } else if (kReset.contains(pos)) {
            tip = tx("Black and white");
        } else if (kPrimary.contains(pos)) {
            tip = tx("Primary Color");
        } else if (kSecondary.contains(pos)) {
            tip = tx("Secondary Color");
        } else if (kMore.contains(pos)) {
            tip = expanded ? tx("Show less") : tx("Show color wheel and sliders");
        }
        setToolTip(tip);
        const bool hoverMore = kMore.contains(pos);
        if (hoverMore != m_hoverMore) {
            m_hoverMore = hoverMore;
            update();
        }
    }

    void leaveEvent(QEvent* /*event*/) override {
        m_hoverMore = false;
        m_pressedMore = false;
        update();
    }

    void mouseReleaseEvent(QMouseEvent* /*event*/) override {
        if (m_pressedMore) {
            m_pressedMore = false;
            update();
        }
    }

    void mousePressEvent(QMouseEvent* event) override {
        const QPointF pos = event->position();
        if (kSwap.contains(pos)) {
            m_panel->swapColors();
        } else if (kReset.contains(pos)) {
            m_panel->setColors(Qt::black, Qt::white);
        } else if (kPrimary.contains(pos)) {
            m_panel->swatchClicked(true);
        } else if (kSecondary.contains(pos)) {
            m_panel->swatchClicked(false);
        } else if (kMore.contains(pos)) {
            m_pressedMore = true;
            m_panel->setExpanded(!expanded);
        }
    }

private:
    ColorsPanel* m_panel;
    bool m_hoverMore = false;
    bool m_pressedMore = false;
};

ColorsPanel::ColorsPanel(QWidget* parent)
    : FloatingPanel(tx("Colors"), parent), m_swatches(new SwatchPair(this)),
      m_palette(new PaletteGrid(this)), m_paletteTools(new QWidget(this)),
      m_addColor(new IconButton(QStringLiteral("swatchAdd"), IconButton::Variant::Ghost, m_paletteTools)),
      m_editor(new ColorEditor(this)), m_grid(new QGridLayout) {
    bodyLayout()->setContentsMargins(10, 0, 10, 8);
    // Next to the color swatches as in the original: add color to palette, palette menu
    auto* tools = new QHBoxLayout(m_paletteTools);
    tools->setContentsMargins(0, 0, 0, 0);
    tools->setSpacing(2);
    m_addColor->setButtonSize(24);
    m_addColor->setIconSize(14);
    m_addColor->setCheckable(true);
    m_addColor->setObjectName(QStringLiteral("paletteAddColor"));
    m_addColor->setToolTip(tx("Add color to palette: then click a palette swatch"));
    auto* menuButton = new IconButton(QStringLiteral("winColors"), IconButton::Variant::Ghost, m_paletteTools);
    menuButton->setButtonSize(24);
    menuButton->setIconSize(14);
    menuButton->setObjectName(QStringLiteral("paletteMenu"));
    menuButton->setToolTip(tx("Palettes"));
    connect(menuButton, &QAbstractButton::clicked, this, [this, menuButton] {
        emit paletteMenuRequested(menuButton->mapToGlobal(QPoint(0, menuButton->height())));
    });
    tools->addWidget(m_addColor);
    tools->addWidget(menuButton);
    bodyLayout()->addLayout(m_grid);
    m_grid->setHorizontalSpacing(14);
    m_grid->setVerticalSpacing(12);
    m_palette->setColors(defaultPalette());
    m_editor->sliderPart()->setFixedWidth(236);
    connect(m_palette, &PaletteGrid::colorClicked, this,
            [this](int index, Qt::MouseButton button, Qt::KeyboardModifiers modifiers) {
                if (m_addColor->isChecked() || (modifiers & Qt::ShiftModifier)) {
                    // "Add color to palette" (or Shift + click): fill the slot with the primary color
                    QVector<QColor> colors = m_palette->colors();
                    colors[index] = m_swatches->primary;
                    m_addColor->setChecked(false);
                    setPalette(colors);
                } else if (button == Qt::RightButton) {
                    setColors(m_swatches->primary, m_palette->colors()[index]);
                } else {
                    setColors(m_palette->colors()[index], m_swatches->secondary);
                }
            });
    connect(m_editor, &ColorEditor::colorEdited, this, [this](const QColor& c) {
        if (m_swatches->editPrimary) {
            setColors(c, m_swatches->secondary);
        } else {
            setColors(m_swatches->primary, c);
        }
    });
    layoutContent();
}

QColor ColorsPanel::primaryColor() const { return m_swatches->primary; }
QColor ColorsPanel::secondaryColor() const { return m_swatches->secondary; }
bool ColorsPanel::isExpanded() const { return m_swatches->expanded; }
const QVector<QColor>& ColorsPanel::palette() const { return m_palette->colors(); }

void ColorsPanel::setPalette(const QVector<QColor>& colors) {
    m_palette->setColors(colors);
    emit paletteChanged();
}

void ColorsPanel::layoutContent() {
    rememberGeometry();
    for (QWidget* w : {static_cast<QWidget*>(m_swatches), m_paletteTools, static_cast<QWidget*>(m_palette), m_editor->wheelPart(),
                       m_editor->sliderPart()}) {
        m_grid->removeWidget(w);
    }
    const bool expanded = m_swatches->expanded;
    // DEVIATION: color wheel in compact mode too (small, next to the color swatches) with the top two
    // palette rows. Expanded, the left side stacks color swatches, large wheel and full palette,
    // the right side holds the sliders – so no empty space is left next to the color swatches.
    m_editor->wheelPart()->setVisible(true);
    m_editor->sliderPart()->setVisible(expanded);
    m_editor->setAlphaBarVisible(!expanded); // expanded, transparency sits with the sliders
    m_palette->setVisibleRows(expanded ? 0 : 2);
    const int paletteWidth = m_palette->sizeHint().width();
    if (expanded) {
        m_editor->wheelPart()->setFixedSize(paletteWidth, 156);
        m_grid->addWidget(m_swatches, 0, 0, Qt::AlignLeft | Qt::AlignTop);
        m_grid->addWidget(m_paletteTools, 0, 0, Qt::AlignRight | Qt::AlignBottom);
        m_grid->addWidget(m_editor->wheelPart(), 1, 0, Qt::AlignTop | Qt::AlignHCenter);
        m_grid->addWidget(m_palette, 2, 0, Qt::AlignTop | Qt::AlignLeft);
        m_grid->addWidget(m_editor->sliderPart(), 0, 1, 3, 1); // full height: rows spread out
    } else {
        // Wheel as tall as the column with the color swatches, palette below across the full width
        m_editor->wheelPart()->setFixedSize(100 + 2 * (8 + 18), 100);
        m_grid->addWidget(m_swatches, 0, 0, Qt::AlignLeft | Qt::AlignTop);
        m_grid->addWidget(m_paletteTools, 1, 0, Qt::AlignLeft | Qt::AlignVCenter);
        m_grid->addWidget(m_editor->wheelPart(), 0, 1, Qt::AlignTop | Qt::AlignHCenter);
        m_grid->addWidget(m_palette, 1, 1, Qt::AlignTop | Qt::AlignLeft);
    }
    syncEditor();
    m_grid->invalidate();
    layout()->activate();
    placeInParent();
}

void ColorsPanel::setExpanded(bool expanded) {
    if (expanded == m_swatches->expanded) {
        return;
    }
    m_swatches->expanded = expanded;
    m_swatches->editPrimary = true;
    m_swatches->update();
    layoutContent();
    emit expandedChanged(expanded);
}

void ColorsPanel::syncEditor() {
    m_editor->setColor(m_swatches->editPrimary ? m_swatches->primary : m_swatches->secondary);
}

void ColorsPanel::swatchClicked(bool primary) {
    if (m_swatches->expanded) {
        // Expanded: a click chooses which color the wheel and sliders edit.
        m_swatches->editPrimary = primary;
        m_swatches->update();
        syncEditor();
    } else {
        editColor(primary);
    }
}

void ColorsPanel::setColors(QColor primary, QColor secondary) { // by value: calls with our own fields are safe
    const bool p = primary != m_swatches->primary;
    const bool s = secondary != m_swatches->secondary;
    m_swatches->primary = primary;
    m_swatches->secondary = secondary;
    m_swatches->update();
    syncEditor();
    if (p) {
        emit primaryColorChanged(primary);
    }
    if (s) {
        emit secondaryColorChanged(secondary);
    }
}

void ColorsPanel::swapColors() {
    // Pass copies: setColors takes references and overwrites the primary color first – with references
    // to our own fields both colors would end up equal (bug "both turn white").

    const QColor primary = m_swatches->secondary;
    const QColor secondary = m_swatches->primary;
    setColors(primary, secondary);
}

void ColorsPanel::editColor(bool primary) {
    ColorDialog dialog(primary ? tx("Primary Color") : tx("Secondary Color"),
                       primary ? m_swatches->primary : m_swatches->secondary, m_palette->colors(), window());
    if (dialog.exec() != QDialog::Accepted) {
        return;
    }
    if (primary) {
        setColors(dialog.color(), m_swatches->secondary);
    } else {
        setColors(m_swatches->primary, dialog.color());
    }
}

} // namespace zen::ui
