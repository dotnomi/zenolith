// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <zen/core/Document.h>
#include <zen/core/Raster.h>
#include <zen/core/Selection.h>
#include <zen/core/Transform.h>

#include <array>

#include <optional>
#include <string>
#include <vector>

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

enum class CursorShape { Arrow, Crosshair, ZoomIn, ZoomOut, OpenHand, ClosedHand, Move, SizeHor, SizeVer, SizeFDiag, SizeBDiag, Rotate };

struct RectF {
    double x = 0;
    double y = 0;
    double width = 0;
    double height = 0;
};

/// Dashed frame (quadrilateral in image coordinates) with handles, e.g. while moving.
struct OverlayFrame {
    std::array<core::PointF, 4> corners{}; ///< top left, top right, bottom right, bottom left
    bool handles = true;
};

/// Sampling source for Paint Bucket, Magic Wand and Color Picker (OPT-09).
enum class SampleSource { Layer, Image };

/// Tool options. The values apply across tools as in the
/// original: the brush width of Paintbrush and Eraser is the same setting ⚠︎.
struct ToolSettings {
    int brushWidth = 2;                                  ///< OPT-02, pixels
    int hardness = 75;                                   ///< OPT-03, percent
    bool antialias = true;                               ///< OPT-05
    core::PaintBlend blend = core::PaintBlend::Normal;   ///< OPT-06 (Normal/Overwrite)
    core::FloodMode floodMode = core::FloodMode::Contiguous; ///< OPT-07
    int tolerance = 50;                                  ///< OPT-08, percent
    SampleSource sampling = SampleSource::Layer;         ///< OPT-09
    int pickerSize = 1;                                  ///< Color Picker: side length (1, 3, 5, …)
    core::SelectionMode selectionMode = core::SelectionMode::Replace; ///< OPT-01
    core::Interpolation interpolation = core::Interpolation::Bicubic; ///< move tools

    [[nodiscard]] core::BrushShape brush() const {
        return {double(brushWidth), hardness / 100.0, antialias};
    }
};

/// Options a tool shows in the context bar.
enum class ToolOption {
    SelectionMode,
    BrushWidth,
    Hardness,
    Antialias,
    Blend,
    FloodMode,
    Tolerance,
    Sampling,
    PickerSize,
    Interpolation, ///< moving: nearest neighbor / bilinear / bicubic
    Finish,        ///< "Finish" button (= Enter)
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
    /// Frame with handles (moving, rectangle selection); nullopt hides it.
    virtual void setOverlayFrame(std::optional<OverlayFrame> frame) = 0;

    [[nodiscard]] virtual ToolSettings& settings() = 0;
    [[nodiscard]] virtual core::ColorBgra primaryColor() const = 0;
    [[nodiscard]] virtual core::ColorBgra secondaryColor() const = 0;
    virtual void setPrimaryColor(core::ColorBgra color) = 0;
    virtual void setSecondaryColor(core::ColorBgra color) = 0;
};

struct ToolInfo {
    std::string id;         ///< stable ID, e.g. "zoom"
    std::string inventoryId; ///< feature inventory, e.g. "TOOL-06"
    std::string name;       ///< display name
    std::string iconName;   ///< resources/icons
    char shortcutKey = 0;   ///< key without modifiers
    std::string statusHint; ///< hint in the status bar
    std::vector<ToolOption> options = {}; ///< context bar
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
    /// The document was changed outside the tool (undo, menu commands,
    /// layer switch). Tools with intermediate state discard it here.
    virtual void documentChanged(ToolContext& /*ctx*/) {}
    /// Paste (EDIT-07): take over `image` floating at `origin`. Only "Move Selected Pixels"
    /// can do that; returns false for other tools.
    virtual bool beginPaste(ToolContext& /*ctx*/, core::ImageBuffer /*image*/, core::Point /*origin*/,
                            const std::string& /*historyName*/) {
        return false;
    }
    /// Diameter of the brush preview at the cursor in image pixels (0 = none).
    [[nodiscard]] virtual double brushPreviewDiameter(const ToolSettings& /*s*/) const { return 0; }
};

} // namespace zen::tools
