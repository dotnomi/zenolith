// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// Layers ▸ Rotate / Zoom (LAY-08, DLG-ROTZOOM). Value ranges as observed in the original 5.2;
// the exact mapping (direction, perspective, pan scale) is reconstructed ⚠︎.

#include <zen/core/Document.h>
#include <zen/core/Transform.h>

#include <vector>

namespace zen::core {

struct RotateZoom {
    enum class Tiling { None, Repeat, Mirror };

    double angle = 0;     ///< rotation in the plane, degrees, −180 … 180; positive = counterclockwise
    double tiltAngle = 0; ///< direction of the tilt axis, degrees, −180 … 180
    double tilt = 0;      ///< tilt, degrees, 0 … 90
    double panX = 0;      ///< −10 … 10, 10 = half the image width ⚠︎
    double panY = 0;
    double zoom = 1;      ///< 0.06 … 16
    int quality = 2;      ///< supersampling per axis, 1 … 8
    Tiling tiling = Tiling::None;
    bool nearest = false; ///< nearest neighbor instead of bilinear

    friend bool operator==(const RotateZoom&, const RotateZoom&) = default;
    [[nodiscard]] bool isIdentity() const {
        return angle == 0 && tilt == 0 && panX == 0 && panY == 0 && zoom == 1;
    }
};

/// Result in the same size as `src`.
[[nodiscard]] ImageBuffer rotateZoom(const ImageBuffer& src, const RotateZoom& params);

/// Writes `pixels` (image size) into the layer, only in the selected area (without a selection: everywhere).
/// Without a history entry (preview).
void writeLayerPixels(Document& document, int layerIndex, const ImageBuffer& pixels);

/// Applies Rotate / Zoom to the active layer, one history step "Rotate / Zoom".
bool rotateZoomLayer(Document& document, const RotateZoom& params);

} // namespace zen::core
