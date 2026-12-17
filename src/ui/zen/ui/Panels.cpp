// SPDX-License-Identifier: GPL-3.0-or-later
#include <zen/ui/Panels.h>

#include <zen/ui/ActionCatalog.h>
#include <zen/ui/LineIcon.h>
#include <zen/ui/Theme.h>
#include <zen/ui/Widgets.h>

#include <QAction>
#include <QButtonGroup>
#include <QGraphicsOpacityEffect>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPropertyAnimation>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

namespace zen::ui {

using tokens::ThemeColors;
namespace m = tokens::metrics;

namespace {

constexpr int kGripHeaderHeight = 22;
constexpr qreal kFadedOpacity = 0.75; // measure against the original ⚠︎
constexpr int kFadeDelayMs = 500;     // measure against the original ⚠︎

QColor themed(Theme::ColorToken token) { return Theme::color(token); }

} // namespace

// --- FloatingPanel ----------------------------------------------------------------------------

FloatingPanel::FloatingPanel(const QString& title, QWidget* parent)
    : QWidget(parent), m_title(title), m_body(new QVBoxLayout), m_effect(new QGraphicsOpacityEffect(this)),
      m_animation(new QPropertyAnimation(m_effect, "opacity", this)) {
    setAttribute(Qt::WA_StyledBackground, false);
    setAttribute(Qt::WA_Hover);
    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(0, headerHeight(), 0, 0);
    root->setSpacing(0);
    root->addLayout(m_body);
    m_body->setContentsMargins(6, 0, 6, 6);
    m_body->setSpacing(0);

    if (!title.isEmpty()) {
        m_close = new IconButton(QStringLiteral("close"), IconButton::Variant::Ghost, this);
        m_close->setButtonSize(24);
        m_close->setIconSize(14);
        m_close->setToolTip(QStringLiteral("Close"));
        connect(m_close, &QAbstractButton::clicked, this, &FloatingPanel::closeRequested);
    }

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
    m_fadeTimer.setSingleShot(true);
    m_fadeTimer.setInterval(kFadeDelayMs);
    connect(&m_fadeTimer, &QTimer::timeout, this, [this] { fadeTo(kFadedOpacity); });
}

int FloatingPanel::headerHeight() const { return m_title.isEmpty() ? kGripHeaderHeight : m::floatTitleHeight; }

void FloatingPanel::setAnchor(Corner corner, QPoint margin) {
    m_corner = corner;
    m_margin = margin;
    placeInParent();
}

void FloatingPanel::placeInParent() {
    if (!parentWidget()) {
        return;
    }
    const QSize ps = parentWidget()->size();
    const QSize s = sizeHint().expandedTo(minimumSizeHint());
    resize(s);
    const bool right = m_corner == Corner::TopRight || m_corner == Corner::BottomRight;
    const bool bottom = m_corner == Corner::BottomLeft || m_corner == Corner::BottomRight;
    int x = right ? ps.width() - s.width() - m_margin.x() : m_margin.x();
    int y = bottom ? ps.height() - s.height() - m_margin.y() : m_margin.y();
    x = std::clamp(x, 0, std::max(0, ps.width() - s.width()));
    y = std::clamp(y, 0, std::max(0, ps.height() - s.height()));
    move(x, y);
}

void FloatingPanel::resizeEvent(QResizeEvent* event) {
    QWidget::resizeEvent(event);
    if (m_close) {
        m_close->move(width() - m_close->width() - 8, (m::floatTitleHeight - m_close->height()) / 2);
    }
}

void FloatingPanel::paintEvent(QPaintEvent* /*event*/) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QRectF r = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);
    QColor bg = themed(&ThemeColors::bgPanel);
    bg.setAlphaF(Theme::panelOpacity());
    p.setPen(QPen(themed(&ThemeColors::borderSubtle), 1));
    p.setBrush(bg);
    p.drawRoundedRect(r, m::floatRadius, m::floatRadius);
    if (m_title.isEmpty()) {
        p.setPen(Qt::NoPen);
        p.setBrush(themed(&ThemeColors::borderControl));
        p.drawRoundedRect(QRectF(width() / 2.0 - 12, 8, 24, 4), 2, 2);
    } else {
        p.setFont(Theme::font(tokens::font::sizeTitle, tokens::font::weightSemibold));
        p.setPen(themed(&ThemeColors::textPrimary));
        p.drawText(QRectF(14, 0, width() - 50, m::floatTitleHeight), Qt::AlignVCenter | Qt::AlignLeft, m_title);
    }
}

void FloatingPanel::mousePressEvent(QMouseEvent* event) {
    if (event->button() == Qt::LeftButton && event->position().y() < headerHeight()) {
        m_dragging = true;
        m_dragOffset = event->position().toPoint();
        raise();
        event->accept();
        return;
    }
    QWidget::mousePressEvent(event);
}

void FloatingPanel::mouseMoveEvent(QMouseEvent* event) {
    if (!m_dragging || !parentWidget()) {
        QWidget::mouseMoveEvent(event);
        return;
    }
    const QSize ps = parentWidget()->size();
    QPoint pos = mapToParent(event->position().toPoint()) - m_dragOffset;
    pos.setX(std::clamp(pos.x(), 0, std::max(0, ps.width() - width())));
    pos.setY(std::clamp(pos.y(), 0, std::max(0, ps.height() - height())));
    move(pos);
    emit geometryChangedByUser();
}

void FloatingPanel::mouseReleaseEvent(QMouseEvent* event) {
    if (!m_dragging || !parentWidget()) {
        QWidget::mouseReleaseEvent(event);
        return;
    }
    m_dragging = false;
    // New anchor corner: the workspace corner closest to the panel's center.
    const QSize ps = parentWidget()->size();
    const bool right = geometry().center().x() > ps.width() / 2;
    const bool bottom = geometry().center().y() > ps.height() / 2;
    m_corner = right ? (bottom ? Corner::BottomRight : Corner::TopRight)
                     : (bottom ? Corner::BottomLeft : Corner::TopLeft);
    m_margin = {right ? ps.width() - geometry().right() - 1 : x(), bottom ? ps.height() - geometry().bottom() - 1 : y()};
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

void FloatingPanel::fadeTo(qreal opacity) {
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
    : FloatingPanel(QString(), parent), m_group(new QButtonGroup(this)) {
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
        b->setAccessibleName(QString::fromStdString(info.name));
        b->setToolTip(QStringLiteral("%1 · %2%3")
                          .arg(QString::fromStdString(info.name))
                          .arg(QChar::fromLatin1(info.shortcutKey))
                          .arg(implemented ? QString() : QStringLiteral(" (in progress)")));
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
            const QString name = QString::fromStdString(row == 0 ? h.baseName() : h.item(row - 1).name());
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
    : FloatingPanel(QStringLiteral("History"), parent), m_list(new HistoryList(this)),
      m_first(new IconButton(QStringLiteral("first"))), m_last(new IconButton(QStringLiteral("last"))) {
    bodyLayout()->addWidget(m_list);
    auto* buttons = new QHBoxLayout;
    buttons->setContentsMargins(2, 6, 2, 0);
    buttons->setSpacing(4);
    auto* undo = new IconButton(QStringLiteral("undo"));
    auto* redo = new IconButton(QStringLiteral("redo"));
    undo->setAction(actions.action(QStringLiteral("EDIT-01")));
    redo->setAction(actions.action(QStringLiteral("EDIT-02")));
    m_first->setToolTip(QStringLiteral("Go to Start"));
    m_last->setToolTip(QStringLiteral("Go to End"));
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

    explicit LayerList(QWidget* parent) : QWidget(parent) {}

    void setDocument(const core::Document* document) {
        m_document = document;
        rebuildThumbnails();
    }

    void rebuildThumbnails() {
        m_thumbnails.clear();
        if (m_document) {
            for (int i = 0; i < m_document->layerCount(); ++i) {
                m_thumbnails.append(thumbnail(m_document->layer(i).surface));
            }
        }
        updateGeometry();
        update();
    }

    [[nodiscard]] QSize sizeHint() const override {
        const int rows = m_document ? std::max(1, std::min(m_document->layerCount(), 6)) : 1;
        return {248, rows * kRowHeight};
    }

protected:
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
            if (index == m_document->activeLayerIndex()) {
                p.setPen(Qt::NoPen);
                p.setBrush(themed(&ThemeColors::bgSelected));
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
                       QStringLiteral("%1 · %2 %").arg(QString::fromLatin1(core::blendModeName(layer.blendMode)))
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
};

LayersPanel::LayersPanel(ActionCatalog& actions, QWidget* parent)
    : FloatingPanel(QStringLiteral("Layers"), parent), m_list(new LayerList(this)) {
    bodyLayout()->addWidget(m_list);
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
    m_list->rebuildThumbnails();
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

class ColorSwatches : public QWidget {
public:
    explicit ColorSwatches(QWidget* parent) : QWidget(parent), m_palette(defaultPalette()) {
        setMinimumSize(sizeHint());
    }

    QColor primary{0x4F, 0x6B, 0xED};
    QColor secondary{Qt::white};

    [[nodiscard]] QSize sizeHint() const override { return {308, 104}; }

protected:
    static constexpr int kPaletteX = 80;

    void paintEvent(QPaintEvent* /*event*/) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        // Primary and secondary color
        paintSwatch(p, QRectF(26, 26, 40, 40), secondary, 10);
        paintSwatch(p, QRectF(8, 8, 40, 40), primary, 10);
        p.setPen(QPen(themed(&ThemeColors::accent), 2));
        p.setBrush(Qt::NoBrush);
        p.drawRoundedRect(QRectF(5, 5, 46, 46), 12, 12);
        paintIcon(p, QStringLiteral("swap"), QRectF(52, 4, 14, 14), themed(&ThemeColors::textSecondary));
        paintSwatch(p, QRectF(6, 56, 11, 11), Qt::black, 3);
        paintSwatch(p, QRectF(13, 63, 11, 11), Qt::white, 3);
        // "More" (expanded view follows in phase 2)
        p.setFont(Theme::font(tokens::font::sizeBody, tokens::font::weightMedium));
        p.setPen(themed(&ThemeColors::textDisabled));
        p.drawText(QRectF(6, 80, 60, 20), Qt::AlignVCenter | Qt::AlignLeft, QStringLiteral("More"));
        paintIcon(p, QStringLiteral("chevronDown"), QRectF(42, 83, 14, 14), themed(&ThemeColors::textDisabled));
        // Palette
        const int sw = m::paletteSwatch;
        const int gap = m::paletteGap;
        for (int i = 0; i < m_palette.size(); ++i) {
            const QRectF r(kPaletteX + (i % 16) * (sw + gap), 2 + (i / 16) * (sw + gap), sw, sw);
            paintSwatch(p, r, m_palette[i], 3);
        }
    }

    void mousePressEvent(QMouseEvent* event) override {
        const int sw = m::paletteSwatch + m::paletteGap;
        const QPoint pos = event->position().toPoint() - QPoint(kPaletteX, 2);
        if (pos.x() < 0 || pos.y() < 0) {
            return;
        }
        const int index = (pos.y() / sw) * 16 + pos.x() / sw;
        if (pos.x() / sw >= 16 || index >= m_palette.size()) {
            return;
        }
        // Left click = primary color, right click = secondary color (as in the original).
        (event->button() == Qt::RightButton ? secondary : primary) = m_palette[index];
        update();
    }

private:
    QVector<QColor> m_palette;
};

ColorsPanel::ColorsPanel(QWidget* parent) : FloatingPanel(QStringLiteral("Colors"), parent), m_swatches(new ColorSwatches(this)) {
    bodyLayout()->setContentsMargins(10, 0, 10, 8);
    bodyLayout()->addWidget(m_swatches);
}

QColor ColorsPanel::primaryColor() const { return m_swatches->primary; }
QColor ColorsPanel::secondaryColor() const { return m_swatches->secondary; }

} // namespace zen::ui
