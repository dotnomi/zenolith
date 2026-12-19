// SPDX-License-Identifier: GPL-3.0-or-later
#include <zen/render/CanvasView.h>

#include <zen/tools/ToolRegistry.h>
#include <zen/tools/ZoomLevels.h>

#include <QKeyEvent>
#include <QFontMetricsF>
#include <QInputMethodEvent>
#include <QTextLayout>
#include <QMouseEvent>
#include <QPainter>
#include <numbers>
#include <QPainterPath>
#include <QScrollBar>
#include <QTabletEvent>
#include <QTimer>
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

/// Rotate cursor: two-thirds circle with arrowheads at both ends; the open gap points in
/// direction `gapDegrees` (mathematical, 0° = right, counterclockwise).
QCursor rotateCursor(double gapDegrees) {
    QPixmap pm(32, 32);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing);
    const QPointF c(16, 16);
    constexpr double radius = 8.5;
    const double startDeg = gapDegrees + 60; // the arc runs 240° counterclockwise
    auto rad = [](double deg) { return deg * std::numbers::pi / 180.0; };
    auto onCircle = [&](double deg) { return c + QPointF(std::cos(rad(deg)), -std::sin(rad(deg))) * radius; };
    // Arrowhead at the arc end, the tip points tangentially into the gap
    auto head = [&](double deg, double sign) {
        const QPointF end = onCircle(deg);
        const QPointF tangent = QPointF(std::sin(rad(deg)), std::cos(rad(deg))) * sign; // clockwise for +1
        const QPointF normal(std::cos(rad(deg)), -std::sin(rad(deg)));
        return QPolygonF{end + normal * 4.2, end + tangent * 5.0, end - normal * 4.2};
    };
    const QPolygonF first = head(startDeg, 1.0);          // start: the gap lies clockwise
    const QPolygonF second = head(startDeg + 240, -1.0);  // end: the gap lies counterclockwise
    const QRectF circle(c.x() - radius, c.y() - radius, 2 * radius, 2 * radius);
    for (int pass = 0; pass < 2; ++pass) {
        const QColor color = pass == 0 ? Qt::white : Qt::black;
        p.setPen(QPen(color, pass == 0 ? 4.2 : 1.7, Qt::SolidLine, Qt::FlatCap, Qt::RoundJoin));
        p.setBrush(Qt::NoBrush);
        p.drawArc(circle, int(startDeg * 16), 240 * 16);
        p.setPen(QPen(color, pass == 0 ? 2.4 : 0.6, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.setBrush(color);
        p.drawPolygon(first);
        p.drawPolygon(second);
    }
    return QCursor(pm, 16, 16);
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
    m_autoScrollTimer = new QTimer(this);
    m_autoScrollTimer->setInterval(30);
    connect(m_autoScrollTimer, &QTimer::timeout, this, &CanvasView::autoScrollStep);
    rebuildBrushes();
}

CanvasView::~CanvasView() {
    if (m_document) {
        m_document->removeListener(m_listenerId);
    }
}

void CanvasView::setDocument(core::Document* document) {
    if (m_document == document) {
        return;
    }
    // Intermediate tool states belong to the old document.
    if (m_tool && m_document) {
        m_tool->deactivate(*this);
    }
    if (m_document) {
        m_document->removeListener(m_listenerId);
    }
    m_document = document;
    m_cache.setDocument(document);
    if (m_document) {
        m_listenerId = m_document->addListener([this](const core::DocumentChange& c) { onDocumentChanged(c); });
    }
    m_overlay.reset();
    m_handles.reset();
    m_caret.reset();
    m_frame.reset();
    rebuildSelectionPath();
    if (m_tool && m_document) {
        m_tool->activate(*this);
    }
    viewport()->update();
}

void CanvasView::commitTool() {
    if (m_tool && m_document) {
        m_tool->commit(*this);
    }
}

bool CanvasView::pasteIntoTool(core::ImageBuffer image, core::Point origin, const std::string& historyName) {
    if (!m_tool || !m_document) {
        return false;
    }
    return m_tool->beginPaste(*this, std::move(image), origin, historyName);
}

core::Point CanvasView::visibleTopLeft() const {
    if (!m_document) {
        return {};
    }
    const QPointF p = viewToDoc({0, 0});
    return {std::max(0, int(std::ceil(p.x() - 1e-9))), std::max(0, int(std::ceil(p.y() - 1e-9)))};
}

void CanvasView::setOverlayFrame(std::optional<tools::OverlayFrame> frame) {
    m_frame = frame;
    viewport()->update();
}

void CanvasView::rebuildSelectionPath() {
    if (!m_antsTimer) {
        // Marching ants: the dash pattern slowly moves around the selection.
        m_antsTimer = new QTimer(this);
        m_antsTimer->setInterval(120);
        connect(m_antsTimer, &QTimer::timeout, this, [this] {
            m_antsOffset = (m_antsOffset + 1) % 8;
            viewport()->update();
        });
    }
    m_selectionPath = QPainterPath();
    if (m_document) {
        for (const auto& loop : m_document->selection().outline()) {
            m_selectionPath.moveTo(loop.front().x, loop.front().y);
            for (std::size_t i = 1; i < loop.size(); ++i) {
                m_selectionPath.lineTo(loop[i].x, loop[i].y);
            }
            m_selectionPath.closeSubpath();
        }
    }
    if (m_selectionPath.isEmpty()) {
        m_antsTimer->stop();
    } else if (!m_antsTimer->isActive()) {
        m_antsTimer->start();
    }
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

void CanvasView::setOptions(const CanvasOptions& options) {
    m_options = options;
    m_cache.setColorManagement(options.colorManagement, m_display);
    rebuildBrushes();
    updateScrollBars();
    viewport()->update();
}

void CanvasView::setDisplayColorSpace(const QColorSpace& space) {
    m_display = space.isValid() ? space : QColorSpace(QColorSpace::SRgb);
    m_cache.setColorManagement(m_options.colorManagement, m_display);
    viewport()->update();
}

int CanvasView::marginX() const {
    return m_options.overscroll ? std::max(kCanvasMargin, viewport()->width() / 2) : kCanvasMargin;
}

int CanvasView::marginY() const {
    return m_options.overscroll ? std::max(kCanvasMargin, viewport()->height() / 2) : kCanvasMargin;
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
    // Create at device resolution so dots and checkerboard stay sharp on HiDPI
    const qreal dpr = viewport()->devicePixelRatioF();
    m_dotsTile = QPixmap(QSize(kDotSpacing, kDotSpacing) * dpr);
    m_dotsTile.setDevicePixelRatio(dpr);
    const QColor background = m_options.background.value_or(m_colors.background);
    m_dotsTile.fill(background);
    {
        QPainter p(&m_dotsTile);
        p.setRenderHint(QPainter::Antialiasing);
        p.setPen(Qt::NoPen);
        // With a custom surroundings color the dots are slightly offset in tone
        p.setBrush(m_options.background ? (background.lightness() < 128 ? background.lighter(130)
                                                                         : background.darker(112))
                                        : m_colors.dots);
        p.drawEllipse(QPointF(kDotSpacing / 2.0, kDotSpacing / 2.0), 1.0, 1.0);
    }
    {
        // Brightness 0.75 gives the familiar gray (≈ #CCCCCC) ⚠︎ mapping estimated
        const double b = std::clamp(m_options.checkerBrightness, 0.0, 1.0);
        const int gray = int(std::lround(255.0 * (0.5 + 0.4 * b)));
        m_checkerDark = std::abs(b - 0.75) < 1e-6 ? m_colors.checkerB : QColor(gray, gray, gray);
    }
}

int CanvasView::checkerCellPixels(double scale) {
    if (!(scale > 0)) {
        return 1;
    }
    return int(std::clamp(std::lround(kCheckerTargetSize / scale), 1L, 1L << 20));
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
                                                              : marginX() - horizontalScrollBar()->value();
    const double oy = (ch + 2 * kCanvasMargin <= vs.height()) ? (vs.height() - ch) / 2.0
                                                               : marginY() - verticalScrollBar()->value();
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
    const int iw = int(std::ceil(m_document->size().width * m_scale));
    const int ih = int(std::ceil(m_document->size().height * m_scale));
    // If the image fits, it is shown centered and not scrolled.
    const bool fitsX = iw + 2 * kCanvasMargin <= vs.width();
    const bool fitsY = ih + 2 * kCanvasMargin <= vs.height();
    horizontalScrollBar()->setRange(0, fitsX ? 0 : std::max(0, iw + 2 * marginX() - vs.width()));
    verticalScrollBar()->setRange(0, fitsY ? 0 : std::max(0, ih + 2 * marginY() - vs.height()));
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
    horizontalScrollBar()->setValue(int(std::lround(marginX() - (viewX - anchorDoc.x() * m_scale))));
    verticalScrollBar()->setValue(int(std::lround(marginY() - (viewY - anchorDoc.y() * m_scale))));
    viewport()->update();
    emit scaleChanged(m_scale);
}

void CanvasView::setScaleCentered(double scale) {
    const QSize vs = viewport()->size();
    zoomAt(scale, vs.width() / 2.0, vs.height() / 2.0);
}

CanvasView::ViewState CanvasView::viewState() const {
    if (!m_document) {
        return {};
    }
    const QSize vs = viewport()->size();
    return {m_scale, viewToDoc({vs.width() / 2.0, vs.height() / 2.0})};
}

void CanvasView::setViewState(const ViewState& state) {
    if (!m_document) {
        return;
    }
    if (state.scale <= 0) {
        fitIfLarger();
        return;
    }
    m_scale = std::clamp(state.scale, tools::kMinZoom, tools::kMaxZoom);
    updateScrollBars();
    const QSize vs = viewport()->size();
    horizontalScrollBar()->setValue(int(std::lround(marginX() - (vs.width() / 2.0 - state.center.x() * m_scale))));
    verticalScrollBar()->setValue(int(std::lround(marginY() - (vs.height() / 2.0 - state.center.y() * m_scale))));
    viewport()->update();
    emit scaleChanged(m_scale);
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
    horizontalScrollBar()->setValue(int(std::lround(marginX() + cx - vs.width() / 2.0)));
    verticalScrollBar()->setValue(int(std::lround(marginY() + cy - vs.height() / 2.0)));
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

void CanvasView::setPrimaryColor(core::ColorBgra color) {
    if (color != m_primary) {
        m_primary = color;
        emit primaryColorChanged(color);
        if (m_tool && m_document) {
            m_tool->settingsChanged(*this); // editable fills, shapes and texts recolor
        }
    }
}

void CanvasView::setSecondaryColor(core::ColorBgra color) {
    if (color != m_secondary) {
        m_secondary = color;
        emit secondaryColorChanged(color);
        if (m_tool && m_document) {
            m_tool->settingsChanged(*this); // editable fills, shapes and texts recolor
        }
    }
}

void CanvasView::settingsChanged() {
    if (m_tool && m_document) {
        m_tool->settingsChanged(*this);
    }
    viewport()->update();
}

void CanvasView::setOverlayCaret(std::optional<std::array<core::PointF, 2>> line) {
    m_caret = line;
    setAttribute(Qt::WA_InputMethodEnabled, line.has_value());
    viewport()->update();
}

tools::TextLayout CanvasView::layoutText(const tools::TextRequest& request) {
    tools::TextLayout out;
    QFont font(QString::fromStdString(request.style.family));
    font.setPixelSize(std::max(1, qRound(request.pixelSize)));
    font.setBold(request.style.bold);
    font.setItalic(request.style.italic);
    font.setUnderline(request.style.underline);
    font.setStrikeOut(request.style.strikeout);
    // Smooth: no hinting; Sharp (Modern): vertical; Sharp (Classic): full ⚠︎ mapping
    switch (request.style.renderMode) {
    case tools::TextRenderMode::Smooth:
        font.setHintingPreference(QFont::PreferNoHinting);
        break;
    case tools::TextRenderMode::SharpModern:
        font.setHintingPreference(QFont::PreferVerticalHinting);
        break;
    case tools::TextRenderMode::SharpClassic:
        font.setHintingPreference(QFont::PreferFullHinting);
        break;
    }
    font.setStyleStrategy(request.antialias ? QFont::PreferAntialias : QFont::NoAntialias);
    const QFontMetricsF fm(font);
    const double lineHeight = fm.lineSpacing();
    out.lineHeight = lineHeight;

    // Split lines, remember the position in the UTF-16 text for each character
    struct Line {
        QString text;
        std::vector<int> utf16; ///< position before each character (+ end)
        std::unique_ptr<QTextLayout> layout;
        double width = 0;
    };
    std::vector<Line> lines(1);
    for (char32_t c : request.text) {
        if (c == U'\n') {
            lines.emplace_back();
            continue;
        }
        Line& l = lines.back();
        l.utf16.push_back(int(l.text.size()));
        l.text += QString::fromUcs4(&c, 1);
    }
    for (Line& l : lines) {
        l.utf16.push_back(int(l.text.size()));
        l.layout = std::make_unique<QTextLayout>(l.text, font);
        l.layout->beginLayout();
        QTextLine tl = l.layout->createLine();
        if (tl.isValid()) {
            tl.setLineWidth(1e6);
            tl.setPosition({0, 0});
        }
        l.layout->endLayout();
        l.width = tl.isValid() ? tl.naturalTextWidth() : 0;
        out.width = std::max(out.width, l.width);
    }
    out.height = lineHeight * double(lines.size());
    auto offsetOf = [&](const Line& l) {
        switch (request.style.align) {
        case tools::TextAlign::Center:
            return std::round((out.width - l.width) / 2);
        case tools::TextAlign::Right:
            return std::round(out.width - l.width);
        case tools::TextAlign::Left:
            break;
        }
        return 0.0;
    };
    for (std::size_t li = 0; li < lines.size(); ++li) {
        const Line& l = lines[li];
        const QTextLine tl = l.layout->lineAt(0);
        const double off = offsetOf(l);
        for (std::size_t k = 0; k < l.utf16.size(); ++k) {
            const double x = tl.isValid() ? tl.cursorToX(l.utf16[k]) : 0;
            out.carets.push_back({off + x, double(li) * lineHeight, lineHeight});
        }
    }

    // Mask with margin for overhangs (italics, descenders)
    const int pad = std::max(4, qRound(request.pixelSize * 0.5));
    out.maskX = -pad;
    out.maskY = -pad;
    out.maskWidth = int(std::ceil(out.width)) + 2 * pad;
    out.maskHeight = int(std::ceil(out.height)) + 2 * pad;
    QImage img(out.maskWidth, out.maskHeight, QImage::Format_ARGB32_Premultiplied);
    img.fill(Qt::transparent);
    {
        QPainter p(&img);
        p.setRenderHint(QPainter::Antialiasing, request.antialias);
        p.setRenderHint(QPainter::TextAntialiasing, request.antialias);
        p.setPen(Qt::black);
        for (std::size_t li = 0; li < lines.size(); ++li) {
            lines[li].layout->draw(&p, QPointF(pad + offsetOf(lines[li]), pad + double(li) * lineHeight));
        }
    }
    out.mask.resize(std::size_t(out.maskWidth) * std::size_t(out.maskHeight));
    for (int y = 0; y < out.maskHeight; ++y) {
        const auto* row = reinterpret_cast<const QRgb*>(img.constScanLine(y));
        for (int x = 0; x < out.maskWidth; ++x) {
            out.mask[std::size_t(y) * std::size_t(out.maskWidth) + std::size_t(x)] = std::uint8_t(qAlpha(row[x]));
        }
    }
    return out;
}

void CanvasView::setOverlayHandles(std::optional<tools::OverlayHandles> handles) {
    m_handles = std::move(handles);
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
    case tools::CursorShape::Move:
        viewport()->setCursor(Qt::SizeAllCursor);
        break;
    case tools::CursorShape::SizeHor:
        viewport()->setCursor(Qt::SizeHorCursor);
        break;
    case tools::CursorShape::SizeVer:
        viewport()->setCursor(Qt::SizeVerCursor);
        break;
    case tools::CursorShape::SizeFDiag:
        viewport()->setCursor(Qt::SizeFDiagCursor);
        break;
    case tools::CursorShape::SizeBDiag:
        viewport()->setCursor(Qt::SizeBDiagCursor);
        break;
    // The gap points inward toward the selection (seen from the pointer at the corner)
    case tools::CursorShape::RotateNE:
        viewport()->setCursor(rotateCursor(225));
        break;
    case tools::CursorShape::RotateNW:
        viewport()->setCursor(rotateCursor(315));
        break;
    case tools::CursorShape::RotateSW:
        viewport()->setCursor(rotateCursor(45));
        break;
    case tools::CursorShape::RotateSE:
        viewport()->setCursor(rotateCursor(135));
        break;
    case tools::CursorShape::Text:
        viewport()->setCursor(Qt::IBeamCursor);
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
        m_cache.setDocument(m_document); // the color profile may have changed (IMG-11)
        break;
    case core::DocumentChange::Kind::Selection:
        rebuildSelectionPath();
        break;
    case core::DocumentChange::Kind::Size:
        m_cache.setDocument(m_document);
        rebuildSelectionPath();
        updateScrollBars();
        break;
    }
    if (m_tool && change.kind != core::DocumentChange::Kind::Pixels) {
        m_tool->documentChanged(*this);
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
    if (!qFuzzyCompare(m_dotsTile.devicePixelRatio(), viewport()->devicePixelRatioF())) {
        rebuildBrushes(); // different screen or different scaling
    }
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
    if (m_options.shadow) {
        drawSoftShadow(p, imageRect, 0, m_colors.imageShadow, 16, 5);
    }
    p.setRenderHint(QPainter::Antialiasing, false);

    const QRect visible = imageRect.intersected(vr);
    if (visible.isEmpty()) {
        return;
    }
    // Checkerboard on the image's pixel grid: every square is a whole number of image pixels
    // and its edges are rounded exactly like the pixel grid and the image tiles.
    if (m_options.transparencyColor) {
        p.fillRect(visible, *m_options.transparencyColor); // "green screen" instead of the checkerboard
    } else {
        const QPointF origin = imageOffset();
        const int cell = checkerCellPixels(m_scale);
        const double cellView = cell * m_scale;
        const core::Size size = m_document->size();
        const int cols = (size.width + cell - 1) / cell;
        const int rows = (size.height + cell - 1) / cell;
        const auto edge = [&](double o, int index, int limit) {
            return int(std::lround(o + std::min(index * cell, limit) * m_scale));
        };
        const int c0 = std::clamp(int(std::floor((visible.left() - origin.x()) / cellView)), 0, cols);
        const int c1 = std::clamp(int(std::ceil((visible.right() + 1 - origin.x()) / cellView)), 0, cols);
        const int r0 = std::clamp(int(std::floor((visible.top() - origin.y()) / cellView)), 0, rows);
        const int r1 = std::clamp(int(std::ceil((visible.bottom() + 1 - origin.y()) / cellView)), 0, rows);
        p.fillRect(visible, m_colors.checkerA);
        QVector<QRect> dark;
        dark.reserve(std::max(0, (c1 - c0) * (r1 - r0) / 2 + 1));
        for (int r = r0; r < r1; ++r) {
            const int top = edge(origin.y(), r, size.height);
            const int bottom = edge(origin.y(), r + 1, size.height);
            for (int c = c0 + ((c0 + r) & 1); c < c1; c += 2) {
                const int left = edge(origin.x(), c, size.width);
                const int right = edge(origin.x(), c + 1, size.width);
                dark.append(QRect(left, top, right - left, bottom - top));
            }
        }
        p.setPen(Qt::NoPen);
        p.setBrush(m_checkerDark);
        p.setClipRect(visible);
        p.drawRects(dark);
        p.setClipping(false);
        p.setBrush(Qt::NoBrush);
    }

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

    // Brush preview: circle at brush size, white and black for contrast on any background.
    if (tools::Tool* t = activeTool(); t && m_cursorPos && !m_spaceHeld && !m_temporaryPan) {
        const double d = t->brushPreviewDiameter(m_settings) * m_scale;
        if (d >= 3.0) {
            p.setRenderHint(QPainter::Antialiasing, true);
            p.setBrush(Qt::NoBrush);
            p.setPen(QPen(QColor(255, 255, 255, 200), 1.5));
            p.drawEllipse(*m_cursorPos, d / 2, d / 2);
            p.setPen(QPen(QColor(0, 0, 0, 200), 0.75));
            p.drawEllipse(*m_cursorPos, d / 2, d / 2);
            p.setRenderHint(QPainter::Antialiasing, false);
        }
    }

    if (!m_selectionPath.isEmpty()) {
        const QPointF origin = docToView({0, 0});
        QTransform toView;
        toView.translate(std::round(origin.x()) + 0.5, std::round(origin.y()) + 0.5);
        toView.scale(m_scale, m_scale);
        const QPainterPath path = toView.map(m_selectionPath);
        p.setRenderHint(QPainter::Antialiasing, false);
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(Qt::white, 1));
        p.drawPath(path);
        QPen ants(Qt::black, 1, Qt::CustomDashLine);
        ants.setDashPattern({4, 4});
        ants.setDashOffset(-m_antsOffset);
        p.setPen(ants);
        p.drawPath(path);
    }

    if (m_frame) {
        // Frame with handles (move, rectangle select)
        QPolygonF poly;
        for (const core::PointF& c : m_frame->corners) {
            poly << docToView({c.x, c.y});
        }
        p.setRenderHint(QPainter::Antialiasing, true);
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(Qt::white, 1));
        p.drawPolygon(poly);
        QPen dashed(Qt::black, 1, Qt::CustomDashLine);
        dashed.setDashPattern({4, 4});
        p.setPen(dashed);
        p.drawPolygon(poly);
        if (m_frame->handles) {
            QVector<QPointF> points;
            for (int i = 0; i < 4; ++i) {
                points << poly[i] << (poly[i] + poly[(i + 1) % 4]) / 2;
            }
            p.setPen(QPen(m_colors.handleBorder, 1.25));
            p.setBrush(Qt::white);
            for (const QPointF& pt : points) {
                p.drawRoundedRect(QRectF(pt.x() - 4, pt.y() - 4, 8, 8), 2, 2);
            }
        }
        p.setRenderHint(QPainter::Antialiasing, false);
    }

    if (m_handles && !m_handles->points.empty()) {
        p.setRenderHint(QPainter::Antialiasing, true);
        QPolygonF poly;
        for (const core::PointF& pt : m_handles->points) {
            poly << docToView({pt.x, pt.y});
        }
        if (m_handles->connect && poly.size() > 1) {
            p.setBrush(Qt::NoBrush);
            p.setPen(QPen(Qt::white, 1));
            p.drawPolyline(poly);
            QPen dashed(Qt::black, 1, Qt::CustomDashLine);
            dashed.setDashPattern({4, 4});
            p.setPen(dashed);
            p.drawPolyline(poly);
        }
        for (int i = 0; i < poly.size(); ++i) {
            const bool hot = i == m_handles->highlighted;
            p.setPen(QPen(m_colors.handleBorder, 1.25));
            p.setBrush(hot ? m_colors.handleBorder : QColor(Qt::white));
            p.drawEllipse(poly[i], hot ? 5.5 : 4.5, hot ? 5.5 : 4.5);
        }
        p.setRenderHint(QPainter::Antialiasing, false);
    }

    if (m_caret) {
        const QPointF a = docToView({(*m_caret)[0].x, (*m_caret)[0].y});
        const QPointF b = docToView({(*m_caret)[1].x, (*m_caret)[1].y});
        p.setPen(QPen(Qt::white, 3));
        p.drawLine(a, b);
        p.setPen(QPen(Qt::black, 1));
        p.drawLine(a, b);
    }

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
    e.pressure = (m_tabletDown && m_options.tabletPressure) ? m_pressure : 1.0;
    return e;
}

void CanvasView::autoScrollStep() {
    if (!m_dragPos || !m_document) {
        m_autoScrollTimer->stop();
        return;
    }
    const QRectF vr = viewport()->rect();
    const QPointF pos = *m_dragPos;
    // The farther outside, the faster (at most 40 px per step) ⚠︎
    auto speed = [](double over) { return std::clamp(over / 2.0, 0.0, 40.0); };
    double dx = 0, dy = 0;
    if (pos.x() < vr.left()) {
        dx = -speed(vr.left() - pos.x());
    } else if (pos.x() > vr.right()) {
        dx = speed(pos.x() - vr.right());
    }
    if (pos.y() < vr.top()) {
        dy = -speed(vr.top() - pos.y());
    } else if (pos.y() > vr.bottom()) {
        dy = speed(pos.y() - vr.bottom());
    }
    const QPoint before(horizontalScrollBar()->value(), verticalScrollBar()->value());
    horizontalScrollBar()->setValue(horizontalScrollBar()->value() + int(std::lround(dx)));
    verticalScrollBar()->setValue(verticalScrollBar()->value() + int(std::lround(dy)));
    if (before == QPoint(horizontalScrollBar()->value(), verticalScrollBar()->value())) {
        return;
    }
    // The tool gets the (same) mouse position over the newly visible image part
    QMouseEvent move(QEvent::MouseMove, pos, viewport()->mapToGlobal(pos), Qt::NoButton, m_dragButtons,
                     m_dragModifiers);
    if (tools::Tool* t = activeTool()) {
        t->pointerMove(*this, pointerEvent(&move));
    }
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
    m_dragPos = event->position();
    m_dragButtons = event->buttons();
    m_dragModifiers = event->modifiers();
}

void CanvasView::mouseMoveEvent(QMouseEvent* event) {
    if (event->buttons() != Qt::NoButton && m_dragPos) {
        m_dragPos = event->position();
        m_dragButtons = event->buttons();
        m_dragModifiers = event->modifiers();
        // Auto-scroll at the view edge (not when panning the view itself)
        const bool outside = !QRectF(viewport()->rect()).contains(event->position());
        if (m_options.autoScroll && outside && activeTool() != m_panTool.get() &&
            m_tool && m_tool->info().id != "pan" && m_tool->info().id != "zoom") {
            if (!m_autoScrollTimer->isActive()) {
                m_autoScrollTimer->start();
            }
        } else {
            m_autoScrollTimer->stop();
        }
    }
    if (m_document) {
        const QPointF doc = viewToDoc(event->position());
        const QPoint px(int(std::floor(doc.x())), int(std::floor(doc.y())));
        emit cursorMoved(px, m_document->bounds().contains({px.x(), px.y()}));
        if (m_tool && m_tool->brushPreviewDiameter(m_settings) > 0) {
            m_cursorPos = event->position();
            viewport()->update();
        }
        if (tools::Tool* t = activeTool()) {
            t->pointerMove(*this, pointerEvent(event));
        }
    }
}

void CanvasView::mouseReleaseEvent(QMouseEvent* event) {
    if (event->buttons() == Qt::NoButton) {
        m_dragPos.reset();
        m_autoScrollTimer->stop();
    }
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

namespace {

/// Translate a key for tools with text input; Key::None without text = not relevant.
tools::KeyInput toKeyInput(const QKeyEvent* event) {
    tools::KeyInput in;
    in.modifiers.shift = event->modifiers().testFlag(Qt::ShiftModifier);
    in.modifiers.ctrl = event->modifiers().testFlag(Qt::ControlModifier);
    in.modifiers.alt = event->modifiers().testFlag(Qt::AltModifier);
    using K = tools::KeyInput::Key;
    switch (event->key()) {
    case Qt::Key_Backspace: in.key = K::Backspace; break;
    case Qt::Key_Delete: in.key = K::Delete; break;
    case Qt::Key_Left: in.key = K::Left; break;
    case Qt::Key_Right: in.key = K::Right; break;
    case Qt::Key_Up: in.key = K::Up; break;
    case Qt::Key_Down: in.key = K::Down; break;
    case Qt::Key_Home: in.key = K::Home; break;
    case Qt::Key_End: in.key = K::End; break;
    case Qt::Key_Return:
    case Qt::Key_Enter: in.key = K::Return; break;
    case Qt::Key_Escape: in.key = K::Escape; break;
    default:
        if (!in.modifiers.ctrl && !event->text().isEmpty()) {
            const QList<uint> ucs4 = event->text().toUcs4();
            for (uint c : ucs4) {
                in.text.push_back(char32_t(c));
            }
        }
        break;
    }
    return in;
}

} // namespace

bool CanvasView::event(QEvent* event) {
    // During text input, letter shortcuts (tool keys) belong to the tool.
    if (event->type() == QEvent::ShortcutOverride && m_tool && m_tool->capturesKeyboard()) {
        auto* key = static_cast<QKeyEvent*>(event);
        const tools::KeyInput in = toKeyInput(key);
        if (in.key != tools::KeyInput::Key::None || !in.text.empty()) {
            event->accept();
            return true;
        }
    }
    return QAbstractScrollArea::event(event);
}

void CanvasView::inputMethodEvent(QInputMethodEvent* event) {
    if (m_tool && m_tool->capturesKeyboard() && !event->commitString().isEmpty()) {
        tools::KeyInput in;
        for (uint c : event->commitString().toUcs4()) {
            in.text.push_back(char32_t(c));
        }
        m_tool->keyInput(*this, in);
        event->accept();
        return;
    }
    QAbstractScrollArea::inputMethodEvent(event);
}

void CanvasView::keyPressEvent(QKeyEvent* event) {
    if (m_tool && m_document && m_tool->capturesKeyboard()) {
        const tools::KeyInput in = toKeyInput(event);
        if ((in.key != tools::KeyInput::Key::None || !in.text.empty()) && m_tool->keyInput(*this, in)) {
            event->accept();
            return;
        }
    }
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
    if ((event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter) && m_tool && m_document) {
        m_tool->commit(*this);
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
    // Remember the pen pressure; the movement itself arrives as a synthetic mouse event (LNX-06).
    switch (event->type()) {
    case QEvent::TabletPress:
    case QEvent::TabletMove:
        m_tabletDown = static_cast<QTabletEvent*>(event)->buttons() != Qt::NoButton;
        m_pressure = std::clamp(double(static_cast<QTabletEvent*>(event)->pressure()), 0.0, 1.0);
        event->ignore();
        return false;
    case QEvent::TabletRelease:
        m_tabletDown = false;
        m_pressure = 1.0;
        event->ignore();
        return false;
    default:
        break;
    }
    if (event->type() == QEvent::Leave) {
        if (m_cursorPos) {
            m_cursorPos.reset();
            viewport()->update();
        }
        emit cursorLeft();
    }
    return QAbstractScrollArea::viewportEvent(event);
}

} // namespace zen::render
