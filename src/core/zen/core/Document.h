// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <zen/core/History.h>
#include <zen/core/Layer.h>
#include <zen/core/Metadata.h>
#include <zen/core/Selection.h>

#include <functional>
#include <memory>
#include <vector>

namespace zen::core {

/// Kind of a document change that views listen to (canvas, Layers panel, tabs).
struct DocumentChange {
    enum class Kind {
        Pixels,          ///< `rect` changed on layer `layerIndex`
        Layers,          ///< layers added, removed or reordered
        LayerProperties, ///< name, visibility, opacity or blend mode of `layerIndex`
        Metadata,        ///< e.g. resolution
        Selection,       ///< selection changed; `rect` covers the old and new selection
        Size,            ///< image size changed (crop, resize)
    };
    Kind kind = Kind::Pixels;
    Rect rect;
    int layerIndex = -1;
};

/// An image: layers of the same size, resolution and history.
class Document {
public:
    explicit Document(Size size);
    Document(const Document&) = delete;
    Document& operator=(const Document&) = delete;

    /// New image with a background layer (like "File ▸ New").
    static std::unique_ptr<Document> createBlank(Size size, ColorBgra background = ColorBgra::white());

    [[nodiscard]] Size size() const { return m_size; }
    [[nodiscard]] Rect bounds() const { return Rect::fromSize(m_size); }

    [[nodiscard]] double dpiX() const { return m_dpiX; }
    [[nodiscard]] double dpiY() const { return m_dpiY; }
    void setDpi(double x, double y);

    /// Color profile, EXIF and XMP from the file; embedded again when saving.
    [[nodiscard]] const ImageMetadata& metadata() const { return m_metadata; }
    void setMetadata(ImageMetadata metadata) { m_metadata = std::move(metadata); }

    [[nodiscard]] int layerCount() const { return static_cast<int>(m_layers.size()); }
    [[nodiscard]] Layer& layer(int index) { return m_layers[static_cast<std::size_t>(index)]; }
    [[nodiscard]] const Layer& layer(int index) const { return m_layers[static_cast<std::size_t>(index)]; }
    /// Inserts a layer (index -1 = top). The layer must have the document size.
    Layer& addLayer(Layer layer, int index = -1);
    Layer removeLayer(int index);
    /// Replaces the whole layer stack (flatten, undo of stack changes).
    void replaceLayers(std::vector<Layer> layers, int activeIndex);
    [[nodiscard]] const std::vector<Layer>& layers() const { return m_layers; }

    [[nodiscard]] int activeLayerIndex() const { return m_activeLayer; }
    void setActiveLayerIndex(int index);

    /// Current selection; empty = nothing selected (everything editable).
    [[nodiscard]] const Selection& selection() const { return m_selection; }
    void setSelection(Selection selection);
    /// Changes size, layers and selection in one step (crop and its undo).
    void replaceContent(Size size, std::vector<Layer> layers, int activeIndex, Selection selection);

    [[nodiscard]] History& history() { return m_history; }
    [[nodiscard]] const History& history() const { return m_history; }
    void undo() { m_history.undo(*this); }
    void redo() { m_history.redo(*this); }

    /// Are there unsaved changes?
    [[nodiscard]] bool isModified() const { return !m_history.isClean(); }

    using Listener = std::function<void(const DocumentChange&)>;
    int addListener(Listener listener);
    void removeListener(int id);
    void notifyChanged(const DocumentChange& change);
    void notifyPixelsChanged(int layerIndex, const Rect& rect) {
        notifyChanged({DocumentChange::Kind::Pixels, rect, layerIndex});
    }

private:
    Size m_size;
    double m_dpiX = 96.0;
    double m_dpiY = 96.0;
    ImageMetadata m_metadata;
    std::vector<Layer> m_layers;
    int m_activeLayer = 0;
    Selection m_selection;
    History m_history;
    std::vector<std::pair<int, Listener>> m_listeners;
    int m_nextListenerId = 1;
};

} // namespace zen::core
