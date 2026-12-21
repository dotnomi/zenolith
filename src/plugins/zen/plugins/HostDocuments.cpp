// SPDX-License-Identifier: GPL-3.0-or-later
// Documents and layers for plugins (plugin API: "Documents").
#include "Host.h"

#include <zen/core/Compositor.h>
#include <zen/core/Document.h>
#include <zen/core/SelectionOperations.h>

#include <QMutex>
#include <QSet>

#include <optional>

namespace zen::plugins::host {

namespace {

using core::Document;

QMutex g_mutex;
/// Documents plugins created and have not handed over: they may change them freely.
QSet<const Document*> g_created;
/// Documents of Zenolith with a running edit (zen_document_begin_edit): state before it.
QHash<const Document*, core::CanvasHistoryItem::State>& edits() {
    static QHash<const Document*, core::CanvasHistoryItem::State> map;
    return map;
}
QHash<const Document*, QString>& editNames() {
    static QHash<const Document*, QString> map;
    return map;
}

Document* doc(zen_document* d) { return reinterpret_cast<Document*>(d); }
const Document* doc(const zen_document* d) { return reinterpret_cast<const Document*>(d); }

bool validLayer(const Document* d, int32_t layer) { return d && layer >= 0 && layer < d->layerCount(); }

/// Documents of Zenolith may only change during an edit, so that it can be undone.
bool writable(const Document* d, const char* function) {
    if (!d) {
        return false;
    }
    QMutexLocker lock(&g_mutex);
    if (g_created.contains(d) || edits().contains(d)) {
        return true;
    }
    lock.unlock();
    warn(nullptr, QStringLiteral("%1: the document can only be changed between zen_document_begin_edit and "
                                 "zen_document_end_edit")
                      .arg(QLatin1String(function)));
    return false;
}

void changed(Document* d, core::DocumentChange::Kind kind) {
    QMutexLocker lock(&g_mutex);
    const bool created = g_created.contains(d);
    lock.unlock();
    if (!created) {
        d->notifyChanged({kind, d->bounds(), -1});
    }
}

bool validBitmap(const zen_bitmap* b) {
    return b && b->pixels && b->width > 0 && b->height > 0 && b->stride >= b->width;
}

// --- Documents ----------------------------------------------------------------------------------

zen_document* create(int32_t width, int32_t height) {
    if (width < 1 || height < 1 || width > 65535 || height > 65535) {
        return nullptr;
    }
    auto* d = new Document(core::Size{width, height});
    QMutexLocker lock(&g_mutex);
    g_created.insert(d);
    return reinterpret_cast<zen_document*>(d);
}

void destroy(zen_document* d) {
    QMutexLocker lock(&g_mutex);
    if (d && g_created.remove(doc(d))) {
        lock.unlock();
        delete doc(d);
    }
}

int32_t width(const zen_document* d) { return d ? doc(d)->size().width : 0; }
int32_t height(const zen_document* d) { return d ? doc(d)->size().height : 0; }
void dpi(const zen_document* d, double* x, double* y) {
    if (x) {
        *x = d ? doc(d)->dpiX() : 0.0;
    }
    if (y) {
        *y = d ? doc(d)->dpiY() : 0.0;
    }
}
void setDpi(zen_document* d, double x, double y) {
    if (writable(doc(d), "zen_document_set_dpi") && x > 0 && y > 0) {
        doc(d)->setDpi(x, y);
        changed(doc(d), core::DocumentChange::Kind::Metadata);
    }
}
int32_t layerCount(const zen_document* d) { return d ? doc(d)->layerCount() : 0; }
int32_t activeLayer(const zen_document* d) { return d ? doc(d)->activeLayerIndex() : -1; }
void setActiveLayer(zen_document* d, int32_t index) {
    if (validLayer(doc(d), index) && writable(doc(d), "zen_document_set_active_layer")) {
        doc(d)->setActiveLayerIndex(index);
        changed(doc(d), core::DocumentChange::Kind::Layers);
    }
}
int32_t addLayer(zen_document* d, const char* name, int32_t index) {
    Document* document = doc(d);
    if (!writable(document, "zen_document_add_layer") || index < -1 || index > document->layerCount()) {
        return -1;
    }
    core::Layer layer;
    layer.name = name && *name ? std::string(name) : tx("Layer %1").arg(document->layerCount() + 1).toStdString();
    layer.surface = core::TiledSurface(document->size());
    const int at = index < 0 ? document->layerCount() : index;
    document->addLayer(std::move(layer), at);
    changed(document, core::DocumentChange::Kind::Layers);
    return at;
}
int32_t removeLayer(zen_document* d, int32_t index) {
    Document* document = doc(d);
    if (!validLayer(document, index) || document->layerCount() < 2 || !writable(document, "zen_document_remove_layer")) {
        return -1;
    }
    (void)document->removeLayer(index);
    changed(document, core::DocumentChange::Kind::Layers);
    return 0;
}
int32_t render(const zen_document* d, zen_bitmap* target) {
    const Document* document = doc(d);
    if (!document || !validBitmap(target) || target->width != document->size().width ||
        target->height != document->size().height || document->layerCount() == 0) {
        return -1;
    }
    core::compositeRect(*document, document->bounds(), reinterpret_cast<core::ColorBgra*>(target->pixels), target->stride);
    return 0;
}
int32_t selection(const zen_document* d, zen_rect* bounds) {
    if (!d || doc(d)->selection().isEmpty()) {
        if (bounds) {
            *bounds = {};
        }
        return 0;
    }
    const core::Rect r = doc(d)->selection().bounds();
    if (bounds) {
        *bounds = {r.x, r.y, r.width, r.height};
    }
    return 1;
}
void selectRect(zen_document* d, zen_rect rect) {
    if (!writable(doc(d), "zen_document_select_rect")) {
        return;
    }
    const core::Rect r = core::Rect{rect.x, rect.y, rect.width, rect.height}.intersected(doc(d)->bounds());
    doc(d)->setSelection(r.isEmpty() ? core::Selection() : core::Selection::fromRect(r));
    changed(doc(d), core::DocumentChange::Kind::Selection);
}

// --- Layers -------------------------------------------------------------------------------------

const char* layerName(const zen_document* d, int32_t layer) {
    thread_local std::string name;
    name = validLayer(doc(d), layer) ? doc(d)->layer(layer).name : std::string();
    return name.c_str();
}
void setLayerName(zen_document* d, int32_t layer, const char* name) {
    if (validLayer(doc(d), layer) && name && writable(doc(d), "zen_layer_set_name")) {
        doc(d)->layer(layer).name = name;
        changed(doc(d), core::DocumentChange::Kind::LayerProperties);
    }
}
int32_t layerVisible(const zen_document* d, int32_t layer) { return validLayer(doc(d), layer) && doc(d)->layer(layer).visible ? 1 : 0; }
void setLayerVisible(zen_document* d, int32_t layer, int32_t visible) {
    if (validLayer(doc(d), layer) && writable(doc(d), "zen_layer_set_visible")) {
        doc(d)->layer(layer).visible = visible != 0;
        changed(doc(d), core::DocumentChange::Kind::LayerProperties);
    }
}
uint8_t layerOpacity(const zen_document* d, int32_t layer) { return validLayer(doc(d), layer) ? doc(d)->layer(layer).opacity : 0; }
void setLayerOpacity(zen_document* d, int32_t layer, uint8_t opacity) {
    if (validLayer(doc(d), layer) && writable(doc(d), "zen_layer_set_opacity")) {
        doc(d)->layer(layer).opacity = opacity;
        changed(doc(d), core::DocumentChange::Kind::LayerProperties);
    }
}
zen_blend_mode layerBlendMode(const zen_document* d, int32_t layer) {
    return validLayer(doc(d), layer) ? static_cast<zen_blend_mode>(doc(d)->layer(layer).blendMode) : ZEN_BLEND_NORMAL;
}
void setLayerBlendMode(zen_document* d, int32_t layer, zen_blend_mode mode) {
    if (validLayer(doc(d), layer) && mode >= 0 && mode < core::kBlendModeCount && writable(doc(d), "zen_layer_set_blend_mode")) {
        doc(d)->layer(layer).blendMode = static_cast<core::BlendMode>(mode);
        changed(doc(d), core::DocumentChange::Kind::LayerProperties);
    }
}
int32_t layerRead(const zen_document* d, int32_t layer, int32_t x, int32_t y, zen_bitmap* target) {
    if (!validLayer(doc(d), layer) || !validBitmap(target)) {
        return -1;
    }
    doc(d)->layer(layer).surface.readRect({x, y, target->width, target->height},
                                          reinterpret_cast<core::ColorBgra*>(target->pixels), target->stride);
    return 0;
}
int32_t layerWrite(zen_document* d, int32_t layer, int32_t x, int32_t y, const zen_bitmap* source) {
    Document* document = doc(d);
    if (!validLayer(document, layer) || !validBitmap(source) || !writable(document, "zen_layer_write")) {
        return -1;
    }
    const core::Rect wanted{x, y, source->width, source->height};
    const core::Rect rect = wanted.intersected(document->bounds());
    if (rect.isEmpty()) {
        return 0;
    }
    const auto* first = reinterpret_cast<const core::ColorBgra*>(source->pixels) +
                        std::ptrdiff_t(rect.y - y) * source->stride + (rect.x - x);
    document->layer(layer).surface.writeRect(rect, first, source->stride);
    QMutexLocker lock(&g_mutex);
    const bool created = g_created.contains(document);
    lock.unlock();
    if (!created) {
        document->notifyPixelsChanged(layer, rect);
    }
    return 0;
}

} // namespace

// --- For the other parts of the host -----------------------------------------------------------

std::unique_ptr<core::Document> takeDocument(zen_document* d) {
    QMutexLocker lock(&g_mutex);
    if (!d || !g_created.remove(doc(d))) {
        return nullptr;
    }
    return std::unique_ptr<core::Document>(doc(d));
}

bool beginEdit(core::Document* d, const QString& name) {
    QMutexLocker lock(&g_mutex);
    if (!d || edits().contains(d) || g_created.contains(d)) {
        return false;
    }
    edits().insert(d, core::CanvasHistoryItem::capture(*d));
    editNames().insert(d, name);
    return true;
}

bool endEdit(core::Document* d, bool keep) {
    QMutexLocker lock(&g_mutex);
    if (!d || !edits().contains(d)) {
        return false;
    }
    core::CanvasHistoryItem::State before = edits().take(d);
    const QString name = editNames().take(d);
    lock.unlock();
    if (!keep) {
        d->replaceContent(before.size, std::move(before.layers), before.activeLayer, std::move(before.selection));
        d->notifyChanged({core::DocumentChange::Kind::Layers, d->bounds(), -1});
        return true;
    }
    core::CanvasHistoryItem::State after = core::CanvasHistoryItem::capture(*d);
    d->history().push(std::make_unique<core::CanvasHistoryItem>(
        (name.isEmpty() ? QStringLiteral("Plugin") : name).toStdString(), "plugin", std::move(before), std::move(after)));
    d->notifyChanged({core::DocumentChange::Kind::Layers, d->bounds(), -1});
    return true;
}

bool editing(const core::Document* d) {
    QMutexLocker lock(&g_mutex);
    return edits().contains(d);
}

void fillDocuments(zen_host_table& t) {
    t.zen_document_create = create;
    t.zen_document_destroy = destroy;
    t.zen_document_width = width;
    t.zen_document_height = height;
    t.zen_document_dpi = dpi;
    t.zen_document_set_dpi = setDpi;
    t.zen_document_layer_count = layerCount;
    t.zen_document_active_layer = activeLayer;
    t.zen_document_set_active_layer = setActiveLayer;
    t.zen_document_add_layer = addLayer;
    t.zen_document_remove_layer = removeLayer;
    t.zen_document_render = render;
    t.zen_document_selection = selection;
    t.zen_document_select_rect = selectRect;
    t.zen_layer_name = layerName;
    t.zen_layer_set_name = setLayerName;
    t.zen_layer_visible = layerVisible;
    t.zen_layer_set_visible = setLayerVisible;
    t.zen_layer_opacity = layerOpacity;
    t.zen_layer_set_opacity = setLayerOpacity;
    t.zen_layer_blend_mode = layerBlendMode;
    t.zen_layer_set_blend_mode = setLayerBlendMode;
    t.zen_layer_read = layerRead;
    t.zen_layer_write = layerWrite;
}

} // namespace zen::plugins::host
