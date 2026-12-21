// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QHash>
#include <QObject>
#include <QString>
#include <QStringList>

#include <functional>
#include <vector>

class QAction;
class QMenu;
class QMenuBar;
class QWidget;

namespace zen::ui {

/// Description of a menu entry. `id` is the feature ID.
struct ActionSpec {
    QString id;
    QString text;
    QString shortcut; ///< Qt notation, e.g. "Ctrl+Shift+S"
    QString icon;
    bool checkable = false;
    bool opensDialog = false; ///< effect with dialog: text gets "…" appended (translatable)
};

/// Entry of a menu: action, separator or submenu.
struct MenuItemSpec {
    enum class Kind { Action, Separator, Submenu };
    Kind kind = Kind::Action;
    QString actionId;
    QString title;                    ///< submenu only
    std::vector<MenuItemSpec> items;  ///< submenu only
};

struct MenuSpec {
    QString title;
    std::vector<MenuItemSpec> items;
};

/// All menus and actions of the main window (SHELL-01).
///
/// Every action exists from the start. As long as no function is bound to it (bind()),
/// it stays disabled – this keeps the menu structure complete and testable.
class ActionCatalog : public QObject {
    Q_OBJECT

public:
    /// An action that does not belong to Zenolith itself (plugins): created after the built-in ones
    /// and added at the end of each of `menus` ("File", "Edit", …, "Effects", a submenu such as
    /// "Effects/Render" or a new menu; created if missing), and as buttons in the bars.
    struct ExtraAction {
        ActionSpec spec;
        QStringList menus;
        bool commandBar = false;
        bool titleBar = false;
    };

    explicit ActionCatalog(QWidget* window, std::vector<ExtraAction> extra = {});

    [[nodiscard]] QAction* action(const QString& id) const;
    [[nodiscard]] const std::vector<ExtraAction>& extraActions() const { return m_extra; }
    [[nodiscard]] bool contains(const QString& id) const { return m_actions.contains(id); }
    /// Binds a function and enables the action.
    void bind(const QString& id, std::function<void()> handler);
    [[nodiscard]] bool isBound(const QString& id) const { return m_bound.contains(id); }
    /// Enables or disables a bound action (unbound ones stay disabled).
    void setAvailable(const QString& id, bool available);

    void populateMenuBar(QMenuBar* bar) const;

    /// "File ▸ Open Recent" (FILE-03): list and open function; the menu is refilled each
    /// time it is opened.

    void setRecentFiles(std::function<QStringList()> list, std::function<void(const QString&)> open);
    [[nodiscard]] QMenu* createHelpMenu(QWidget* parent) const;

    [[nodiscard]] static const std::vector<ActionSpec>& actionSpecs();
    [[nodiscard]] static const std::vector<MenuSpec>& menuSpecs();

private:
    void addItems(QMenu* menu, const std::vector<MenuItemSpec>& items) const;

    void addExtraItems(QMenuBar* bar) const;

    std::vector<ExtraAction> m_extra;
    std::function<QStringList()> m_recentList;
    std::function<void(const QString&)> m_recentOpen;
    QHash<QString, QAction*> m_actions;
    QHash<QString, bool> m_bound;
    QWidget* m_window;
};

} // namespace zen::ui
