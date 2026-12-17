// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <zen/core/Document.h>

#include <optional>
#include <string>

namespace zen::tools {

enum class PointerButton { None, Left, Right, Middle };

struct Modifiers {
    bool shift = false;
    bool ctrl = false;
    bool alt = false;
};

/// Pointer event in image and view coordinates.
struct PointerEvent {
    double docX = 0;
    double docY = 0;
    double viewX = 0;
    double viewY = 0;
    PointerButton button = PointerButton::None; ///< triggering or pressed button
    Modifiers modifiers;
};

enum class CursorShape { Arrow, Crosshair, ZoomIn, ZoomOut, OpenHand, ClosedHand };

struct RectF {
    double x = 0;
    double y = 0;
    double width = 0;
    double height = 0;
};

/// What a tool needs from the canvas. The canvas (render) implements it.
class ToolContext {
public:
    virtual ~ToolContext() = default;

    [[nodiscard]] virtual core::Document* document() = 0;
    [[nodiscard]] virtual double scale() const = 0;
    /// Zooms so that the image point under (viewX, viewY) stays there.
    virtual void zoomAt(double newScale, double viewX, double viewY) = 0;
    virtual void zoomToRect(const RectF& docRect) = 0;
    /// Moves the visible area by (dx, dy) view pixels.
    virtual void scrollBy(double dx, double dy) = 0;
    virtual void setCursor(CursorShape shape) = 0;
    /// Dashed rectangle over the image (e.g. zoom frame); nullopt hides it.
    virtual void setOverlayRect(std::optional<RectF> docRect) = 0;
};

struct ToolInfo {
    std::string id;         ///< stable ID, e.g. "zoom"
    std::string inventoryId; ///< feature inventory, e.g. "TOOL-06"
    std::string name;       ///< display name
    std::string iconName;   ///< resources/icons
    char shortcutKey = 0;   ///< key without modifiers
    std::string statusHint; ///< hint in the status bar
};

/// A tool.
/// The options (OptionSet) for the context bar arrive with the first painting tools in phase 2.
class Tool {
public:
    virtual ~Tool() = default;

    [[nodiscard]] virtual ToolInfo info() const = 0;
    virtual void activate(ToolContext& /*ctx*/) {}
    virtual void deactivate(ToolContext& /*ctx*/) {}
    virtual void pointerDown(ToolContext& /*ctx*/, const PointerEvent& /*e*/) {}
    virtual void pointerMove(ToolContext& /*ctx*/, const PointerEvent& /*e*/) {}
    virtual void pointerUp(ToolContext& /*ctx*/, const PointerEvent& /*e*/) {}
    virtual void modifiersChanged(ToolContext& /*ctx*/, const Modifiers& /*m*/) {}
    /// Enter
    virtual bool commit(ToolContext& /*ctx*/) { return true; }
    /// Esc
    virtual void cancel(ToolContext& /*ctx*/) {}
};

} // namespace zen::tools
