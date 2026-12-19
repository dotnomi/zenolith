// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// Image menu (IMG-02 … IMG-09) and Layers menu (LAY-01 … LAY-11). Every function creates exactly
// one history entry and returns false if there is nothing to do.

#include <zen/core/Document.h>
#include <zen/core/Resample.h>

#include <optional>
#include <string>

namespace zen::core {

// --- Image ------------------------------------------------------------------------------------

enum class FlipDirection { Horizontal, Vertical };

/// Image ▸ Flip Horizontal/Vertical (IMG-05/06): all layers and the selection.
bool flipImage(Document& document, FlipDirection direction);

/// Image ▸ Rotate (IMG-07/08/09): quarter turns clockwise (1, 2 or 3).
bool rotateImage(Document& document, int quarterTurnsClockwise);

/// Image ▸ Resize (IMG-03). The selection is scaled along.
bool resizeImage(Document& document, Size size, ResamplingMode mode, bool gammaCorrect, double dpiX, double dpiY);

/// Canvas anchor (3 × 3 grid, DLG-CANVAS).
enum class Anchor { TopLeft, Top, TopRight, Left, Center, Right, BottomLeft, Bottom, BottomRight };
[[nodiscard]] const char* anchorName(Anchor anchor);
/// Position of the old image in the new canvas.
[[nodiscard]] Point anchorOffset(Size oldSize, Size newSize, Anchor anchor);

/// Image ▸ Canvas Size (IMG-04). `fill` colors the new area of the bottom layer;
/// nullopt = transparent. The other layers stay transparent there.
bool resizeCanvas(Document& document, Size size, Anchor anchor, std::optional<ColorBgra> fill);


// --- Layers -----------------------------------------------------------------------------------

/// Name of a new layer: "Layer n" with the smallest free number ≥ 2.
[[nodiscard]] std::string nextLayerName(const Document& document);

/// LAY-01: new transparent layer above the active one, becomes active.
bool addNewLayer(Document& document);
/// LAY-02: delete the active layer (the last layer stays).
bool deleteLayer(Document& document);
/// LAY-03: duplicate the active layer (copy above it, becomes active).
bool duplicateLayer(Document& document);
/// LAY-04: merge the active layer with its blend mode and opacity into the one below.
bool mergeLayerDown(Document& document);
/// LAY-10/11: move the active layer one step up (+1) or down (−1).
bool moveLayer(Document& document, int delta);
/// LAY-18/19: move the active layer to position `target` (0 = bottom).
bool moveLayerTo(Document& document, int target);
/// LAY-06/07: flip the active layer ("Flip Horizontal" / "Flip Vertical").
bool flipLayer(Document& document, FlipDirection direction);
/// LAY-13: rotate the active layer by 180° ("Rotate 180°").
bool rotateLayer180(Document& document);

struct LayerProperties {
    std::string name;
    bool visible = true;
    BlendMode blendMode = BlendMode::Normal;
    std::uint8_t opacity = 255;
    friend bool operator==(const LayerProperties&, const LayerProperties&) = default;
};
[[nodiscard]] LayerProperties layerProperties(const Layer& layer);
/// LAY-09 / eye icon: change the properties of a layer.
bool setLayerProperties(Document& document, int index, const LayerProperties& properties,
                        std::string historyName = "Layer Properties");
/// LAY-09 / eye icon as in the original: one history step of its own per changed property
/// ("Layer Name", "Layer Opacity", "Layer Blend Mode", "Layer Visibility").
/// Returns the number of steps.
int commitLayerProperties(Document& document, int index, const LayerProperties& properties);
/// Without a history entry (live preview in the dialog).
void applyLayerProperties(Document& document, int index, const LayerProperties& properties);

/// LAY-05 and "Paste into New Layer": image as a new layer above the active one, at `position`.
/// With `growCanvas` the canvas (anchored top left) is extended to the image if it is larger.
bool addImageAsLayer(Document& document, const ImageBuffer& image, std::string name, Point position, bool growCanvas,
                     std::string historyName, std::string iconName);

} // namespace zen::core
