// SPDX-License-Identifier: GPL-3.0-or-later
#include <zen/core/History.h>

#include <algorithm>

namespace zen::core {

void History::setBase(std::string name, std::string iconName) {
    m_baseName = std::move(name);
    m_baseIcon = std::move(iconName);
    notify();
}

void History::push(std::unique_ptr<HistoryItem> item) {
    m_items.erase(m_items.begin() + m_position, m_items.end());
    if (m_cleanPosition > m_position) {
        m_cleanPosition = -1; // The saved state is no longer reachable.
    }
    m_items.push_back(std::move(item));
    m_position = count();
    notify();
}

void History::undo(Document& document) {
    if (!canUndo()) {
        return;
    }
    --m_position;
    m_items[static_cast<std::size_t>(m_position)]->undo(document);
    notify();
}

void History::redo(Document& document) {
    if (!canRedo()) {
        return;
    }
    m_items[static_cast<std::size_t>(m_position)]->redo(document);
    ++m_position;
    notify();
}

void History::goTo(Document& document, int position) {
    position = std::clamp(position, 0, count());
    while (m_position > position) {
        --m_position;
        m_items[static_cast<std::size_t>(m_position)]->undo(document);
    }
    while (m_position < position) {
        m_items[static_cast<std::size_t>(m_position)]->redo(document);
        ++m_position;
    }
    notify();
}

void History::clear() {
    m_items.clear();
    m_position = 0;
    m_cleanPosition = 0;
    notify();
}

void History::notify() {
    if (m_listener) {
        m_listener();
    }
}

} // namespace zen::core
