// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdint>

#include <zen/core/Document.h>
#include <zen/core/Gradient.h>
#include <zen/core/Shapes.h>
#include <zen/core/Stroke.h>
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
    double pressure = 1.0; ///< pen pressure 0 … 1 (mouse: 1)
};

enum class CursorShape { Arrow, Crosshair, ZoomIn, ZoomOut, OpenHand, ClosedHand, Move, SizeHor, SizeVer, SizeFDiag, SizeBDiag,
                         RotateNE, RotateSE, RotateSW, RotateNW, ///< rotate at the respective corner
                         Text };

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

/// Handles over the image (gradient, line/curve): circles, optionally connected.
struct OverlayHandles {
    std::vector<core::PointF> points;
    bool connect = false;   ///< dashed line through the points
    int highlighted = -1;   ///< highlighted point (under the pointer)
};

enum class TextAlign : std::uint8_t { Left, Center, Right };
/// Text rendering mode of the original: Smooth, Sharp (Modern), Sharp (Classic).
enum class TextRenderMode : std::uint8_t { Smooth, SharpModern, SharpClassic };

/// Font for the Text tool (TOOL-17).
struct TextStyle {
    std::string family = "Noto Sans"; ///< ⚠︎ original: Calibri (not freely available)
    double pointSize = 12;
    bool fixed96 = true; ///< metric: "Fixed (96 DPI)" instead of "Points (Image DPI)"
    bool bold = false;
    bool italic = false;
    bool underline = false;
    bool strikeout = false;
    TextAlign align = TextAlign::Left;
    TextRenderMode renderMode = TextRenderMode::SharpModern;
};

/// Request to the canvas to lay out text (text layout needs Qt, tools do not).
struct TextRequest {
    std::u32string text;  ///< lines separated by '\n'
    TextStyle style;
    double pixelSize = 16; ///< font size in image pixels
    bool antialias = true;
};

/// Result: coverage mask relative to the top left corner of the first line and
/// caret positions before each character (text.size() + 1 of them).
struct TextLayout {
    int maskX = 0;
    int maskY = 0;
    int maskWidth = 0;
    int maskHeight = 0;
    std::vector<std::uint8_t> mask;
    struct Caret {
        double x = 0;
        double y = 0;
        double height = 0;
    };
    std::vector<Caret> carets;
    double width = 0;      ///< widest line
    double height = 0;     ///< all lines
    double lineHeight = 0;
};

/// Keyboard input for tools that accept text.
struct KeyInput {
    enum class Key { None, Backspace, Delete, Left, Right, Up, Down, Home, End, Return, Escape };
    Key key = Key::None;
    std::u32string text; ///< typed characters (only with Key::None)
    Modifiers modifiers;
};

/// Sampling source for Paint Bucket, Magic Wand and Color Picker (OPT-09).
enum class SampleSource { Layer, Image };

/// Tool options. The values apply across tools as in the
/// original: the brush width of Paintbrush and Eraser is the same setting ⚠︎.
/// Color Picker, "After click" (as in the original 5.2).
enum class PickerAfter : std::uint8_t { Keep, PreviousTool, Pencil };

/// Size constraint of the rectangle and ellipse selection as in the original 5.2.
enum class SelectionSize : std::uint8_t { Any, FixedRatio, FixedSize };

struct ToolSettings {
    int brushWidth = 2;                                  ///< OPT-02, pixels
    int hardness = 75;                                   ///< OPT-03, percent
    int brushSpacing = 15;                               ///< Paintbrush "Spacing": dab spacing in % of the brush size
    bool antialias = true;                               ///< OPT-05
    core::PaintBlend blend = core::PaintBlend::Normal;   ///< OPT-06: overwrite or blend according to blendMode
    core::BlendMode blendMode = core::BlendMode::Normal; ///< OPT-06: blend mode (all layer blend modes)
    core::FloodMode floodMode = core::FloodMode::Contiguous; ///< OPT-07
    int tolerance = 50;                                  ///< OPT-08, percent
    SampleSource sampling = SampleSource::Layer;         ///< OPT-09
    int pickerSize = 1;                                  ///< Color Picker: side length (1, 3, 5, 11, 31, 51)
    PickerAfter pickerAfter = PickerAfter::Keep;         ///< Color Picker: "After click"
    core::SelectionMode selectionMode = core::SelectionMode::Replace; ///< OPT-01
    core::Interpolation interpolation = core::Interpolation::Bicubic; ///< move tools
    core::GradientType gradientType = core::GradientType::Linear;     ///< gradient
    core::GradientRepeat gradientRepeat = core::GradientRepeat::None;
    bool gradientAlpha = false; ///< transparency gradient instead of color gradient
    core::CurveType curveType = core::CurveType::Spline;   ///< line/curve (original: Spline preselected)
    core::LineCap lineStartCap = core::LineCap::Flat;      ///< OPT-10
    core::LineCap lineEndCap = core::LineCap::Flat;
    core::DashStyle lineDash = core::DashStyle::Solid;
    core::ShapeKind shapeKind = core::ShapeKind::Rectangle;          ///< shapes
    core::ShapeDrawType shapeDrawType = core::ShapeDrawType::Outline; ///< OPT-11
    TextStyle text;                                                   ///< Text tool
    bool recolorSampleSecondary = false; ///< Recolor: sampling "Secondary color" instead of "Once"
    bool tolerancePremultiplied = true;  ///< tolerance alpha mode: premultiplied / straight
    int fillHatch = 0;                   ///< OPT-04 fill pattern: 0 = solid color, otherwise hatch (core/Hatch.h)
    SelectionSize selectionSize = SelectionSize::Any; ///< rectangle/ellipse selection: size constraint
    int selectionWidth = 400;             ///< width for fixed size or ratio ⚠︎ default read off the original
    int selectionHeight = 300;
    bool moveGammaCorrect = true;         ///< moving: gamma mode "Gamma corrected" (otherwise ignore)
    bool pressure = true;                 ///< use pen pressure (Paintbrush, Eraser, Clone Stamp, Recolor)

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
    GradientType,  ///< seven type buttons
    GradientMode,  ///< color gradient / transparency gradient
    GradientRepeat,
    CurveType,     ///< straight / spline / Bézier
    LineStyle,     ///< OPT-10: start, dash pattern, end
    DashStyle,     ///< dash pattern only (shapes)
    ShapeKind,     ///< shape catalog
    ShapeDrawType, ///< OPT-11
    Font,          ///< font family
    FontSize,      ///< size and metric
    FontStyle,     ///< bold, italic, underline, strikethrough
    TextRenderMode,
    TextAlign,
    RecolorSampling,    ///< sampling: once / secondary color
    ToleranceAlphaMode, ///< premultiplied / straight
    FillPattern,        ///< OPT-04 fill pattern
    PickerAfter,        ///< Color Picker: tool after the click
    Spacing,            ///< Paintbrush: dab spacing
    SelectionSize,      ///< all sizes / fixed ratio / fixed size with width and height
    GammaMode,          ///< moving: gamma corrected / ignore gamma
    Pressure,           ///< pen pressure on / off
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
    /// Handles; nullopt hides them.
    virtual void setOverlayHandles(std::optional<OverlayHandles> handles) = 0;

    [[nodiscard]] virtual ToolSettings& settings() = 0;
    [[nodiscard]] virtual core::ColorBgra primaryColor() const = 0;
    [[nodiscard]] virtual core::ColorBgra secondaryColor() const = 0;
    virtual void setPrimaryColor(core::ColorBgra color) = 0;
    virtual void setSecondaryColor(core::ColorBgra color) = 0;
    /// Lay out text (Text tool). Without text layout: empty result.
    [[nodiscard]] virtual TextLayout layoutText(const TextRequest& /*request*/) { return {}; }
    /// Caret as a vertical line in image coordinates; nullopt hides it.
    virtual void setOverlayCaret(std::optional<std::array<core::PointF, 2>> /*line*/) {}
    /// Switch tools (Color Picker "After click"); empty ID = previous tool.
    virtual void requestTool(const std::string& /*id*/) {}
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
    /// An option in the context bar has changed.
    virtual void settingsChanged(ToolContext& /*ctx*/) {}
    /// Paste (EDIT-07): take over `image` floating at `origin`. Only "Move Selected Pixels"
    /// can do that; returns false for other tools.
    virtual bool beginPaste(ToolContext& /*ctx*/, core::ImageBuffer /*image*/, core::Point /*origin*/,
                            const std::string& /*historyName*/) {
        return false;
    }
    /// Tool is currently accepting text: shortcuts without Ctrl/Alt go to keyInput.
    [[nodiscard]] virtual bool capturesKeyboard() const { return false; }
    /// Key; true = handled.
    virtual bool keyInput(ToolContext& /*ctx*/, const KeyInput& /*key*/) { return false; }
    /// Diameter of the brush preview at the cursor in image pixels (0 = none).
    [[nodiscard]] virtual double brushPreviewDiameter(const ToolSettings& /*s*/) const { return 0; }
};

} // namespace zen::tools
