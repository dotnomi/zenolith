// SPDX-License-Identifier: GPL-3.0-or-later
// Navigation tools of phase 1: Zoom (TOOL-06) and Pan (TOOL-08).
#include <zen/tools/ToolRegistry.h>
#include <zen/tools/ZoomLevels.h>

#include <algorithm>
#include <cmath>

namespace zen::tools {

namespace {

const ToolInfo& catalogInfo(const char* id) {
    for (const ToolInfo& info : toolCatalog()) {
        if (info.id == id) {
            return info;
        }
    }
    return toolCatalog().front();
}

/// Click = zoom in, right-click = zoom out, drag a rectangle = zoom to area.
class ZoomTool final : public Tool {
public:
    ToolInfo info() const override { return catalogInfo("zoom"); }

    void activate(ToolContext& ctx) override { ctx.setCursor(CursorShape::ZoomIn); }
    void deactivate(ToolContext& ctx) override {
        m_dragging = false;
        ctx.setOverlayRect(std::nullopt);
    }

    void pointerDown(ToolContext& ctx, const PointerEvent& e) override {
        if (e.button != PointerButton::Left && e.button != PointerButton::Right) {
            return;
        }
        m_button = e.button;
        m_start = e;
        m_dragging = false;
        ctx.setCursor(e.button == PointerButton::Right ? CursorShape::ZoomOut : CursorShape::ZoomIn);
    }

    void pointerMove(ToolContext& ctx, const PointerEvent& e) override {
        if (m_button != PointerButton::Left) {
            return;
        }
        constexpr double kDragThreshold = 4.0; // view pixels
        if (!m_dragging && std::hypot(e.viewX - m_start.viewX, e.viewY - m_start.viewY) >= kDragThreshold) {
            m_dragging = true;
        }
        if (m_dragging) {
            ctx.setOverlayRect(rectBetween(m_start, e));
        }
    }

    void pointerUp(ToolContext& ctx, const PointerEvent& e) override {
        if (m_button == PointerButton::None) {
            return;
        }
        if (m_dragging) {
            const RectF r = rectBetween(m_start, e);
            ctx.setOverlayRect(std::nullopt);
            if (r.width >= 1 && r.height >= 1) {
                ctx.zoomToRect(r);
            }
        } else if (m_button == PointerButton::Left) {
            ctx.zoomAt(nextZoomIn(ctx.scale()), e.viewX, e.viewY);
        } else {
            ctx.zoomAt(nextZoomOut(ctx.scale()), e.viewX, e.viewY);
        }
        m_dragging = false;
        m_button = PointerButton::None;
        ctx.setCursor(CursorShape::ZoomIn);
    }

    void cancel(ToolContext& ctx) override {
        m_dragging = false;
        m_button = PointerButton::None;
        ctx.setOverlayRect(std::nullopt);
    }

private:
    static RectF rectBetween(const PointerEvent& a, const PointerEvent& b) {
        const double x0 = std::min(a.docX, b.docX);
        const double y0 = std::min(a.docY, b.docY);
        return {x0, y0, std::abs(a.docX - b.docX), std::abs(a.docY - b.docY)};
    }

    PointerButton m_button = PointerButton::None;
    PointerEvent m_start;
    bool m_dragging = false;
};

/// Dragging moves the visible area.
class PanTool final : public Tool {
public:
    ToolInfo info() const override { return catalogInfo("pan"); }

    void activate(ToolContext& ctx) override { ctx.setCursor(CursorShape::OpenHand); }

    void pointerDown(ToolContext& ctx, const PointerEvent& e) override {
        if (e.button == PointerButton::None) {
            return;
        }
        m_active = true;
        m_lastX = e.viewX;
        m_lastY = e.viewY;
        ctx.setCursor(CursorShape::ClosedHand);
    }

    void pointerMove(ToolContext& ctx, const PointerEvent& e) override {
        if (!m_active) {
            return;
        }
        ctx.scrollBy(m_lastX - e.viewX, m_lastY - e.viewY);
        m_lastX = e.viewX;
        m_lastY = e.viewY;
    }

    void pointerUp(ToolContext& ctx, const PointerEvent& /*e*/) override {
        m_active = false;
        ctx.setCursor(CursorShape::OpenHand);
    }

    void cancel(ToolContext& ctx) override { pointerUp(ctx, {}); }

private:
    bool m_active = false;
    double m_lastX = 0;
    double m_lastY = 0;
};

} // namespace

std::unique_ptr<Tool> createZoomTool() { return std::make_unique<ZoomTool>(); }
std::unique_ptr<Tool> createPanTool() { return std::make_unique<PanTool>(); }

} // namespace zen::tools
