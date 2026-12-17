// SPDX-License-Identifier: GPL-3.0-or-later
#include <zen/render/CanvasView.h>

#include <zen/tools/ToolRegistry.h>
#include <zen/tools/ZoomLevels.h>

#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QScrollBar>
#include <QWheelEvent>

#include <algorithm>
#include <cmath>

namespace zen::render {

namespace {

constexpr int kCanvasMargin = 40; ///< margin around the image when it is larger than the view
constexpr int kFitPadding = 24;   ///< padding when fitting
constexpr int kDotSpacing = 20;

tools::PointerButton toButton(Qt::MouseButton b) {
    switch (b) {
    case Qt::LeftButton:
        return tools::PointerButton::Left;
    case Qt::RightButton:
        return tools::PointerButton::Right;
    case Qt::MiddleButton:
        return tools::PointerButton::Middle;
    default:
        return tools::PointerButton::None;
    }
}

tools::PointerButton toButton(Qt::MouseButtons b) {
    if (b & Qt::LeftButton) {
        return tools::PointerButton::Left;
    }
    if (b & Qt::RightButton) {
        return tools::PointerButton::Right;
    }
    if (b & Qt::MiddleButton) {
        return tools::PointerButton::Middle;
    }
    return tools::PointerButton::None;
}

/// Magnifier cursor with plus or minus (own graphic, double outline for any background).
QCursor magnifierCursor(bool zoomIn) {
    QPixmap pm(32, 32);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing);
    for (int pass = 0; pass < 2; ++pass) {
        QPen pen(pass == 0 ? Qt::white : Qt::black, pass == 0 ? 4.0 : 1.6, Qt::SolidLine, Qt::RoundCap);
        p.setPen(pen);
        p.setBrush(Qt::NoBrush);
        p.drawEllipse(QPointF(12, 12), 8, 8);
        p.drawLine(QPointF(18, 18), QPointF(26, 26));
        p.drawLine(QPointF(8, 12), QPointF(16, 12));
        if (zoomIn) {
            p.drawLine(QPointF(12, 8), QPointF(12, 16));
        }
    }
    return QCursor(pm, 12, 12);
}

} // namespace

CanvasView::CanvasView(QWidget* parent) : QAbstractScrollArea(parent), m_panTool(tools::createPanTool()) {
    setFrameShape(QFrame::NoFrame);
    setFocusPolicy(Qt::StrongFocus);
    setMouseTracking(true);
    viewport()->setMouseTracking(true);
    viewport()->setAttribute(Qt::WA_OpaquePaintEvent);
    setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    rebuildBrushes();
}

CanvasView::~CanvasView() {
    if (m_document) {
        m_document->removeListener(m_listenerId);
    }
}

void CanvasView::setDocument(core::Document* document) {
    if (m_document) {
        m_document->removeListener(m_listenerId);
    }
    m_document = document;
    m_cache.setDocument(document);
    if (m_document) {
        m_listenerId = m_document->addListener([this](const core::DocumentChange& c) { onDocumentChanged(c); });
    }
    m_overlay.reset();
    fitIfLarger();
}

void CanvasView::setTool(tools::Tool* tool) {
    if (m_tool == tool) {
        return;
    }
    if (m_tool) {
        m_tool->deactivate(*this);
    }
    m_tool = tool;
    if (m_tool) {
        m_tool->activate(*this);
    } else {
        setCursor(tools::CursorShape::Arrow);
    }
}

void CanvasView::setColors(const CanvasColors& colors) {
    m_colors = colors;
    rebuildBrushes();
    viewport()->update();
}

void CanvasView::setPanelShadows(const QVector<QRect>& rects, int radius) {
    m_panelShadows = rects;
    m_panelRadius = radius;
    viewport()->update();
}

void CanvasView::setPixelGridVisible(bool visible) {
    m_pixelGrid = visible;
    viewport()->update();
}

void CanvasView::rebuildBrushes() {
    m_dotsTile = QPixmap(kDotSpacing, kDotSpacing);
    m_dotsTile.fill(m_colors.background);
    {
        QPainter p(&m_dotsTile);
        p.setRenderHint(QPainter::Antialiasing);
        p.setPen(Qt::NoPen);
        p.setBrush(m_colors.dots);
        p.drawEllipse(QPointF(kDotSpacing / 2.0, kDotSpacing / 2.0), 1.0, 1.0);
    }
    m_checkerTile = QPixmap(16, 16);
    m_checkerTile.fill(m_colors.checkerA);
    {
        QPainter p(&m_checkerTile);
        p.fillRect(0, 0, 8, 8, m_colors.checkerB);
        p.fillRect(8, 8, 8, 8, m_colors.checkerB);
    }
}

// --- Coordinates ------------------------------------------------------------------------

QPointF CanvasView::imageOffset() const {
    if (!m_document) {
        return {};
    }
    const QSize vs = viewport()->size();
    const double cw = m_document->size().width * m_scale;
    const double ch = m_document->size().height * m_scale;
    const double ox = (cw + 2 * kCanvasMargin <= vs.width()) ? (vs.width() - cw) / 2.0
                                                              : kCanvasMargin - horizontalScrollBar()->value();
    const double oy = (ch + 2 * kCanvasMargin <= vs.height()) ? (vs.height() - ch) / 2.0
                                                               : kCanvasMargin - verticalScrollBar()->value();
    return {std::round(ox), std::round(oy)};
}

QRect CanvasView::imageViewRect() const {
    if (!m_document) {
        return {};
    }
    const QPointF o = imageOffset();
    const int l = int(o.x());
    const int t = int(o.y());
    const int r = int(std::lround(o.x() + m_document->size().width * m_scale));
    const int b = int(std::lround(o.y() + m_document->size().height * m_scale));
    return {l, t, std::max(1, r - l), std::max(1, b - t)};
}

QPointF CanvasView::viewToDoc(QPointF view) const {
    const QPointF o = imageOffset();
    return {(view.x() - o.x()) / m_scale, (view.y() - o.y()) / m_scale};
}

QPointF CanvasView::docToView(QPointF doc) const {
    const QPointF o = imageOffset();
    return {o.x() + doc.x() * m_scale, o.y() + doc.y() * m_scale};
}

void CanvasView::updateScrollBars() {
    const QSize vs = viewport()->size();
    if (!m_document) {
        horizontalScrollBar()->setRange(0, 0);
        verticalScrollBar()->setRange(0, 0);
        return;
    }
    const int cw = int(std::ceil(m_document->size().width * m_scale)) + 2 * kCanvasMargin;
    const int ch = int(std::ceil(m_document->size().height * m_scale)) + 2 * kCanvasMargin;
    horizontalScrollBar()->setRange(0, std::max(0, cw - vs.width()));
    verticalScrollBar()->setRange(0, std::max(0, ch - vs.height()));
    horizontalScrollBar()->setPageStep(vs.width());
    verticalScrollBar()->setPageStep(vs.height());
    horizontalScrollBar()->setSingleStep(20);
    verticalScrollBar()->setSingleStep(20);
}

// --- Zoom ---------------------------------------------------------------------------------

void CanvasView::zoomAt(double newScale, double viewX, double viewY) {
    if (!m_document) {
        return;
    }
    newScale = std::clamp(newScale, tools::kMinZoom, tools::kMaxZoom);
    const QPointF anchorDoc = viewToDoc({viewX, viewY});
    m_scale = newScale;
    updateScrollBars();
    // Keep the image point under the anchor fixed: offset = anchor − image point · zoom
    horizontalScrollBar()->setValue(int(std::lround(kCanvasMargin - (viewX - anchorDoc.x() * m_scale))));
    verticalScrollBar()->setValue(int(std::lround(kCanvasMargin - (viewY - anchorDoc.y() * m_scale))));
    viewport()->update();
    emit scaleChanged(m_scale);
}

void CanvasView::setScaleCentered(double scale) {
    const QSize vs = viewport()->size();
    zoomAt(scale, vs.width() / 2.0, vs.height() / 2.0);
}

void CanvasView::zoomIn() { setScaleCentered(tools::nextZoomIn(m_scale)); }
void CanvasView::zoomOut() { setScaleCentered(tools::nextZoomOut(m_scale)); }
void CanvasView::actualSize() { setScaleCentered(1.0); }

void CanvasView::fitToWindow() {
    if (!m_document) {
        return;
    }
    const QSize vs = viewport()->size();
    const double sx = double(std::max(1, vs.width() - 2 * kFitPadding)) / m_document->size().width;
    const double sy = double(std::max(1, vs.height() - 2 * kFitPadding)) / m_document->size().height;
    m_scale = std::clamp(std::min(sx, sy), tools::kMinZoom, tools::kMaxZoom);
    updateScrollBars();
    horizontalScrollBar()->setValue(horizontalScrollBar()->maximum() / 2);
    verticalScrollBar()->setValue(verticalScrollBar()->maximum() / 2);
    viewport()->update();
    emit scaleChanged(m_scale);
}

void CanvasView::fitIfLarger() {
    if (!m_document) {
        updateScrollBars();
        viewport()->update();
        return;
    }
    const QSize vs = viewport()->size();
    const bool larger = m_document->size().width > vs.width() - 2 * kFitPadding ||
                        m_document->size().height > vs.height() - 2 * kFitPadding;
    if (larger) {
        fitToWindow();
    } else {
        m_scale = 1.0;
        updateScrollBars();
        viewport()->update();
        emit scaleChanged(m_scale);
    }
}

void CanvasView::zoomToRect(const tools::RectF& r) {
    if (!m_document || r.width <= 0 || r.height <= 0) {
        return;
    }
    const QSize vs = viewport()->size();
    const double s = std::min(vs.width() / r.width, vs.height() / r.height);
    m_scale = std::clamp(s, tools::kMinZoom, tools::kMaxZoom);
    updateScrollBars();
    const double cx = (r.x + r.width / 2) * m_scale;
    const double cy = (r.y + r.height / 2) * m_scale;
    horizontalScrollBar()->setValue(int(std::lround(kCanvasMargin + cx - vs.width() / 2.0)));
    verticalScrollBar()->setValue(int(std::lround(kCanvasMargin + cy - vs.height() / 2.0)));
    viewport()->update();
    emit scaleChanged(m_scale);
}

void CanvasView::scrollBy(double dx, double dy) {
    horizontalScrollBar()->setValue(horizontalScrollBar()->value() + int(std::lround(dx)));
    verticalScrollBar()->setValue(verticalScrollBar()->value() + int(std::lround(dy)));
}

void CanvasView::setOverlayRect(std::optional<tools::RectF> docRect) {
    m_overlay = docRect;
    viewport()->update();
}

void CanvasView::setCursor(tools::CursorShape shape) {
    if (!m_temporaryPan && !m_spaceHeld) {
        m_toolCursor = shape;
    }
    applyCursor(shape);
}

void CanvasView::applyCursor(tools::CursorShape shape) {
    switch (shape) {
    case tools::CursorShape::Arrow:
        viewport()->setCursor(Qt::ArrowCursor);
        break;
    case tools::CursorShape::Crosshair:
        viewport()->setCursor(Qt::CrossCursor);
        break;
    case tools::CursorShape::ZoomIn:
        viewport()->setCursor(magnifierCursor(true));
        break;
    case tools::CursorShape::ZoomOut:
        viewport()->setCursor(magnifierCursor(false));
        break;
    case tools::CursorShape::OpenHand:
        viewport()->setCursor(Qt::OpenHandCursor);
        break;
    case tools::CursorShape::ClosedHand:
        viewport()->setCursor(Qt::ClosedHandCursor);
        break;
    }
}

// --- Document changes -------------------------------------------------------------------------

void CanvasView::onDocumentChanged(const core::DocumentChange& change) {
    switch (change.kind) {
    case core::DocumentChange::Kind::Pixels:
        m_cache.invalidate(change.rect);
        break;
    case core::DocumentChange::Kind::Layers:
    case core::DocumentChange::Kind::LayerProperties:
        m_cache.clear();
        break;
    case core::DocumentChange::Kind::Metadata:
        break;
    }
    viewport()->update();
}

// --- Painting ---------------------------------------------------------------------------------

void CanvasView::drawSoftShadow(QPainter& p, const QRect& rect, int radius, const QColor& color, int spread,
                                int dy) const {
    // Soft shadow from staggered, semi-transparent rectangles.
    p.setPen(Qt::NoPen);
    QColor c = color;
    const double perLayer = color.alphaF() / spread;
    for (int i = spread; i >= 1; --i) {
        c.setAlphaF(perLayer * (1.0 - double(i - 1) / spread));
        p.setBrush(c);
        p.drawRoundedRect(QRectF(rect).adjusted(-i, -i + dy, i, i + dy), radius + i, radius + i);
    }
}

void CanvasView::paintEvent(QPaintEvent* /*event*/) {
    QPainter p(viewport());
    const QRect vr = viewport()->rect();
    p.fillRect(vr, QBrush(m_dotsTile));

    p.setRenderHint(QPainter::Antialiasing, true);
    for (const QRect& r : m_panelShadows) {
        drawSoftShadow(p, r, m_panelRadius, m_colors.panelShadow, 14, 6);
    }
    if (!m_document) {
        return;
    }

    const QRect imageRect = imageViewRect();
    drawSoftShadow(p, imageRect, 0, m_colors.imageShadow, 16, 5);
    p.setRenderHint(QPainter::Antialiasing, false);

    const QRect visible = imageRect.intersected(vr);
    if (visible.isEmpty()) {
        return;
    }
    p.setBrushOrigin(imageRect.topLeft());
    p.fillRect(visible, QBrush(m_checkerTile));
    p.setBrushOrigin(0, 0);

    // Choose the mipmap level: as coarse as possible without dropping below 50 % of its resolution.
    int level = 0;
    while (level < m_cache.maxLevel() && m_scale * (1 << (level + 1)) <= 1.0) {
        ++level;
    }
    const double levelScale = m_scale * (1 << level);
    p.setRenderHint(QPainter::SmoothPixmapTransform, levelScale < 1.0);

    const QPointF o = imageOffset();
    const QPointF docTL = viewToDoc(visible.topLeft());
    const QPointF docBR = viewToDoc(visible.bottomRight() + QPoint(1, 1));
    const int span = TileCache::levelSpan(level);
    const int tx0 = std::max(0, int(std::floor(docTL.x() / span)));
    const int ty0 = std::max(0, int(std::floor(docTL.y() / span)));
    const int tx1 = std::min(m_cache.tilesX(level) - 1, int(std::floor(docBR.x() / span)));
    const int ty1 = std::min(m_cache.tilesY(level) - 1, int(std::floor(docBR.y() / span)));
    p.setClipRect(visible);
    for (int ty = ty0; ty <= ty1; ++ty) {
        for (int tx = tx0; tx <= tx1; ++tx) {
            const core::Rect r = m_cache.tileRect(level, tx, ty);
            // Round edges to whole pixels so neighboring tiles join without gaps.
            const int l = int(std::lround(o.x() + r.left() * m_scale));
            const int t = int(std::lround(o.y() + r.top() * m_scale));
            const int rr = int(std::lround(o.x() + r.right() * m_scale));
            const int b = int(std::lround(o.y() + r.bottom() * m_scale));
            const QImage img = m_cache.tile(level, tx, ty);
            p.drawImage(QRect(l, t, rr - l, b - t), img);
        }
    }

    if (m_pixelGrid && m_scale >= kPixelGridMinScale) {
        p.setPen(QPen(QColor(127, 127, 127, 150), 0));
        QVector<QLine> lines;
        const int x0 = std::max(0, int(std::floor(docTL.x())));
        const int x1 = std::min(m_document->size().width, int(std::ceil(docBR.x())));
        const int y0 = std::max(0, int(std::floor(docTL.y())));
        const int y1 = std::min(m_document->size().height, int(std::ceil(docBR.y())));
        for (int x = x0; x <= x1; ++x) {
            const int vx = int(std::lround(o.x() + x * m_scale));
            lines.append(QLine(vx, visible.top(), vx, visible.bottom()));
        }
        for (int y = y0; y <= y1; ++y) {
            const int vy = int(std::lround(o.y() + y * m_scale));
            lines.append(QLine(visible.left(), vy, visible.right(), vy));
        }
        p.drawLines(lines);
    }
    p.setClipping(false);

    if (m_overlay) {
        const QPointF a = docToView({m_overlay->x, m_overlay->y});
        const QPointF b = docToView({m_overlay->x + m_overlay->width, m_overlay->y + m_overlay->height});
        const QRectF r = QRectF(a, b).normalized().adjusted(0.5, 0.5, -0.5, -0.5);
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(Qt::white, 1));
        p.drawRect(r);
        QPen dashed(Qt::black, 1, Qt::CustomDashLine);
        dashed.setDashPattern({4, 4});
        p.setPen(dashed);
        p.drawRect(r);
    }
}

void CanvasView::resizeEvent(QResizeEvent* event) {
    QAbstractScrollArea::resizeEvent(event);
    updateScrollBars();
}

void CanvasView::scrollContentsBy(int /*dx*/, int /*dy*/) { viewport()->update(); }

// --- Input ------------------------------------------------------------------------------------

tools::PointerEvent CanvasView::pointerEvent(const QMouseEvent* event) const {
    const QPointF pos = event->position();
    const QPointF doc = viewToDoc(pos);
    tools::PointerEvent e;
    e.docX = doc.x();
    e.docY = doc.y();
    e.viewX = pos.x();
    e.viewY = pos.y();
    e.button = event->type() == QEvent::MouseMove ? toButton(event->buttons()) : toButton(event->button());
    e.modifiers = {event->modifiers().testFlag(Qt::ShiftModifier), event->modifiers().testFlag(Qt::ControlModifier),
                   event->modifiers().testFlag(Qt::AltModifier)};
    return e;
}

tools::Tool* CanvasView::activeTool() const { return (m_temporaryPan || m_spaceHeld) ? m_panTool.get() : m_tool; }

void CanvasView::mousePressEvent(QMouseEvent* event) {
    setFocus(Qt::MouseFocusReason);
    if (!m_document) {
        return;
    }
    if (event->button() == Qt::MiddleButton && !m_spaceHeld) {
        m_temporaryPan = true;
    }
    if (tools::Tool* t = activeTool()) {
        t->pointerDown(*this, pointerEvent(event));
    }
}

void CanvasView::mouseMoveEvent(QMouseEvent* event) {
    if (m_document) {
        const QPointF doc = viewToDoc(event->position());
        const QPoint px(int(std::floor(doc.x())), int(std::floor(doc.y())));
        emit cursorMoved(px, m_document->bounds().contains({px.x(), px.y()}));
        if (tools::Tool* t = activeTool()) {
            t->pointerMove(*this, pointerEvent(event));
        }
    }
}

void CanvasView::mouseReleaseEvent(QMouseEvent* event) {
    if (!m_document) {
        return;
    }
    if (tools::Tool* t = activeTool()) {
        t->pointerUp(*this, pointerEvent(event));
    }
    if (m_temporaryPan && event->button() == Qt::MiddleButton) {
        m_temporaryPan = false;
        applyCursor(m_spaceHeld ? tools::CursorShape::OpenHand : m_toolCursor);
    }
}

void CanvasView::wheelEvent(QWheelEvent* event) {
    if (!m_document) {
        return;
    }
    const QPoint angle = event->angleDelta();
    if (event->modifiers().testFlag(Qt::ControlModifier)) {
        m_wheelAccumulator += angle.y();
        while (std::abs(m_wheelAccumulator) >= 120) {
            const bool in = m_wheelAccumulator > 0;
            m_wheelAccumulator += in ? -120 : 120;
            const double target = in ? tools::nextZoomIn(m_scale) : tools::nextZoomOut(m_scale);
            zoomAt(target, event->position().x(), event->position().y());
        }
        event->accept();
        return;
    }
    QPoint delta = event->pixelDelta();
    if (delta.isNull()) {
        delta = angle / 120 * 60;
    }
    if (event->modifiers().testFlag(Qt::ShiftModifier)) {
        delta = QPoint(delta.y(), delta.x());
    }
    scrollBy(-delta.x(), -delta.y());
    event->accept();
}

void CanvasView::keyPressEvent(QKeyEvent* event) {
    if (event->key() == Qt::Key_Space && !event->isAutoRepeat()) {
        m_spaceHeld = true;
        applyCursor(tools::CursorShape::OpenHand);
        event->accept();
        return;
    }
    if (event->key() == Qt::Key_Escape && m_tool) {
        m_tool->cancel(*this);
        event->accept();
        return;
    }
    QAbstractScrollArea::keyPressEvent(event);
}

void CanvasView::keyReleaseEvent(QKeyEvent* event) {
    if (event->key() == Qt::Key_Space && !event->isAutoRepeat()) {
        m_spaceHeld = false;
        m_panTool->cancel(*this);
        applyCursor(m_toolCursor);
        event->accept();
        return;
    }
    QAbstractScrollArea::keyReleaseEvent(event);
}

void CanvasView::focusOutEvent(QFocusEvent* event) {
    if (m_spaceHeld) {
        m_spaceHeld = false;
        applyCursor(m_toolCursor);
    }
    QAbstractScrollArea::focusOutEvent(event);
}

bool CanvasView::viewportEvent(QEvent* event) {
    if (event->type() == QEvent::Leave) {
        emit cursorLeft();
    }
    return QAbstractScrollArea::viewportEvent(event);
}

} // namespace zen::render
