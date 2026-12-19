// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstddef>
#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace zen::core {

class Document;

/// One entry in the history (command pattern).
class HistoryItem {
public:
    virtual ~HistoryItem() = default;

    [[nodiscard]] virtual std::string name() const = 0;
    /// Icon name from resources/icons for the History panel.
    [[nodiscard]] virtual std::string iconName() const = 0;

    virtual void undo(Document& document) = 0;
    virtual void redo(Document& document) = 0;

    [[nodiscard]] virtual std::size_t memoryUsage() const { return 0; }
};

/// Entry without a change of its own, e.g. "Finish Gradient": marks the end of an edit,
/// so the history shows the same steps as the original.
class MarkerHistoryItem final : public HistoryItem {
public:
    MarkerHistoryItem(std::string name, std::string iconName)
        : m_name(std::move(name)), m_iconName(std::move(iconName)) {}
    [[nodiscard]] std::string name() const override { return m_name; }
    [[nodiscard]] std::string iconName() const override { return m_iconName; }
    void undo(Document& /*document*/) override {}
    void redo(Document& /*document*/) override {}

private:
    std::string m_name;
    std::string m_iconName;
};

/// History of a document.
///
/// Position 0 is the initial state ("Open" or "New Image"), which itself cannot be
/// undone. Position n means: the first n entries are applied.
class History {
public:
    History() = default;
    History(const History&) = delete;
    History& operator=(const History&) = delete;

    void setBase(std::string name, std::string iconName);
    [[nodiscard]] const std::string& baseName() const { return m_baseName; }
    [[nodiscard]] const std::string& baseIconName() const { return m_baseIcon; }

    /// Adds an already applied entry and discards the redo entries.
    void push(std::unique_ptr<HistoryItem> item);

    [[nodiscard]] int count() const { return static_cast<int>(m_items.size()); }
    [[nodiscard]] int position() const { return m_position; }
    [[nodiscard]] const HistoryItem& item(int index) const { return *m_items[static_cast<std::size_t>(index)]; }

    [[nodiscard]] bool canUndo() const { return m_position > 0; }
    [[nodiscard]] bool canRedo() const { return m_position < count(); }
    void undo(Document& document);
    void redo(Document& document);
    /// Jumps to a position (click in the History panel, "Go to Start"/"Go to End").
    void goTo(Document& document, int position);

    /// Marks the current state as saved.
    void setClean() { m_cleanPosition = m_position; }
    [[nodiscard]] bool isClean() const { return m_cleanPosition == m_position; }
    /// No state is saved (e.g. after crash recovery).
    void setDirty() { m_cleanPosition = -1; }

    void clear();

    using Listener = std::function<void()>;
    void setListener(Listener listener) { m_listener = std::move(listener); }

private:
    void notify();

    std::vector<std::unique_ptr<HistoryItem>> m_items;
    int m_position = 0;
    int m_cleanPosition = 0;
    std::string m_baseName = "New Image";
    std::string m_baseIcon = "new";
    Listener m_listener;
};

} // namespace zen::core
