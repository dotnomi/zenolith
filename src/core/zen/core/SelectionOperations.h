// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <zen/core/Document.h>

#include <memory>
#include <string>
#include <vector>

namespace zen::core {

/// History entry for a selection change.
class SelectionHistoryItem final : public HistoryItem {
public:
    SelectionHistoryItem(std::string name, std::string iconName, Selection before, Selection after)
        : m_name(std::move(name)), m_icon(std::move(iconName)), m_before(std::move(before)), m_after(std::move(after)) {}

    [[nodiscard]] std::string name() const override { return m_name; }
    [[nodiscard]] std::string iconName() const override { return m_icon; }
    void undo(Document& document) override { document.setSelection(m_before); }
    void redo(Document& document) override { document.setSelection(m_after); }

private:
    std::string m_name;
    std::string m_icon;
    Selection m_before;
    Selection m_after;
};

/// Several entries as one step (e.g. move pixels = pixels + selection).
class CompoundHistoryItem final : public HistoryItem {
public:
    CompoundHistoryItem(std::string name, std::string iconName, std::vector<std::unique_ptr<HistoryItem>> items)
        : m_name(std::move(name)), m_icon(std::move(iconName)), m_items(std::move(items)) {}

    [[nodiscard]] std::string name() const override { return m_name; }
    [[nodiscard]] std::string iconName() const override { return m_icon; }
    void undo(Document& document) override;
    void redo(Document& document) override;
    [[nodiscard]] std::size_t memoryUsage() const override;

private:
    std::string m_name;
    std::string m_icon;
    std::vector<std::unique_ptr<HistoryItem>> m_items;
};

/// History entry for size + layers + selection (crop).
class CanvasHistoryItem final : public HistoryItem {
public:
    struct State {
        Size size;
        std::vector<Layer> layers;
        int activeLayer = 0;
        Selection selection;
    };
    CanvasHistoryItem(std::string name, std::string iconName, State before, State after)
        : m_name(std::move(name)), m_icon(std::move(iconName)), m_before(std::move(before)), m_after(std::move(after)) {}
    static State capture(const Document& document);

    [[nodiscard]] std::string name() const override { return m_name; }
    [[nodiscard]] std::string iconName() const override { return m_icon; }
    void undo(Document& document) override { restore(document, m_before); }
    void redo(Document& document) override { restore(document, m_after); }

private:
    static void restore(Document& document, const State& state);

    std::string m_name;
    std::string m_icon;
    State m_before;
    State m_after;
};

/// Sets the selection and creates a history entry if it changes.
/// An empty selection as the result means "Deselect All".
bool changeSelection(Document& document, Selection selection, std::string name, std::string iconName);

/// Edit ▸ Select All (EDIT-11)
bool selectAll(Document& document);
/// Edit ▸ Deselect All (EDIT-12)
bool deselect(Document& document);
/// Edit ▸ Invert Selection (EDIT-15)
bool invertSelection(Document& document);
/// Edit ▸ Erase Selection (EDIT-13): selected pixels of the active layer become transparent.
bool eraseSelection(Document& document, const std::string& name = "Erase Selection",
                    const std::string& iconName = "delete");
/// Edit ▸ Fill Selection (EDIT-14) with a color.
bool fillSelection(Document& document, ColorBgra color);
/// Image ▸ Crop to Selection (IMG-01). Pixels outside a non-rectangular
/// selection become transparent, as in the original.
bool cropToSelection(Document& document);

/// Calls `fn(y, x0, x1)` for every span that lies in `area` and may be edited:
/// the selection, or all of `area` if nothing is selected.
template <typename Fn>
void forEachEditableSpan(const Selection& selection, const Rect& area, Fn&& fn) {
    for (int y = area.top(); y < area.bottom(); ++y) {
        if (selection.isEmpty()) {
            fn(y, area.left(), area.right());
            continue;
        }
        for (const Span& s : selection.row(y)) {
            const int x0 = std::max(s.x0, area.left());
            const int x1 = std::min(s.x1, area.right());
            if (x1 > x0) {
                fn(y, x0, x1);
            }
        }
    }
}

} // namespace zen::core
