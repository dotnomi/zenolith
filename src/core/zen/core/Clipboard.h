// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <zen/core/Document.h>
#include <zen/core/Transform.h>

#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

namespace zen::core {

/// What "Copy" (EDIT-04) or "Copy Merged" (EDIT-05) puts on the clipboard:
/// the selected pixels of the active layer (or of the composited image) within the bounding
/// rectangle of the selection; unselected pixels in it are transparent. Without a selection, the
/// whole image.
struct CopiedPixels {
    ImageBuffer image;
    Point origin; ///< position in the image (for "Paste" at the same spot)
};
[[nodiscard]] std::optional<CopiedPixels> copyPixels(const Document& document, bool merged);

/// EDIT-03: copy (done by the caller) and clear the selection – one history step
/// "Cut". Without a selection, the whole active layer is cleared.
bool cutPixels(Document& document);

/// Selection outline for the clipboard (EDIT-06 / EDIT-10), custom binary format:
/// "ZENSEL1", int32 top, int32 rows, per row int32 n + n × (int32 x0, int32 x1), little endian.
[[nodiscard]] std::vector<std::uint8_t> serializeSelection(const Selection& selection);
[[nodiscard]] std::optional<Selection> deserializeSelection(const std::vector<std::uint8_t>& bytes);

/// EDIT-10: combine the selection from the clipboard with the current one.
bool pasteSelection(Document& document, const Selection& pasted, SelectionMode mode);

/// EDIT-09 "Paste into New Image": document with the image as the background layer.
[[nodiscard]] std::unique_ptr<Document> documentFromImage(const ImageBuffer& image);

/// Where to paste: at `preferred` (top-left corner of the visible area), shifted so that
/// the image fits on the canvas as fully as possible ⚠︎ rule in the original estimated.
[[nodiscard]] Point pastePosition(Size canvas, Size image, Point preferred);

} // namespace zen::core
