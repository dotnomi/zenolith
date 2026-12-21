// SPDX-License-Identifier: GPL-3.0-or-later
#include <zen/ui/ActionCatalog.h>

#include <zen/effects/Effect.h>
#include <zen/ui/CrashReport.h>
#include <zen/ui/LineIcon.h>
#include <zen/ui/Translate.h>

#include <QAction>
#include <QFileInfo>
#include <QKeySequence>
#include <QMenu>
#include <QMenuBar>
#include <QWidget>

#include <algorithm>

namespace zen::ui {

namespace {

MenuItemSpec act(const char* id) { return {MenuItemSpec::Kind::Action, QString::fromLatin1(id), {}, {}}; }
MenuItemSpec sep() { return {MenuItemSpec::Kind::Separator, {}, {}, {}}; }
MenuItemSpec sub(const QString& title, std::vector<MenuItemSpec> items) {
    return {MenuItemSpec::Kind::Submenu, {}, title, std::move(items)};
}

std::vector<MenuItemSpec> effectMenuItems(const std::string& category) {
    std::vector<MenuItemSpec> items;
    for (const effects::CatalogEntry& e : effects::effectCatalog()) {
        if (e.category == category) {
            items.push_back({MenuItemSpec::Kind::Action, QString::fromStdString(e.inventoryId), {}, {}});
        }
    }
    return items;
}

} // namespace

const std::vector<ActionSpec>& ActionCatalog::actionSpecs() {
    // Texts and shortcuts as in the original.
    // Secondary bindings marked ⚠︎ are deliberately missing until verified against the original (P0-KEYS).
    static const std::vector<ActionSpec> kSpecs = [] {
        std::vector<ActionSpec> specs = {
        // File
        {"FILE-01", "&New…", "Ctrl+N", "new"},
        {"FILE-02", "&Open…", "Ctrl+O", "open"},
        {"FILE-03-CLEAR", "Clear List", "", ""},
        {"FILE-04", "From Scanner or Camera…", "", ""},
        {"FILE-05", "&Save", "Ctrl+S", "save"},
        {"FILE-06", "Save &As…", "Ctrl+Shift+S", ""},
        {"FILE-07", "Save All", "Ctrl+Alt+S", ""},
        {"FILE-08", "&Print…", "Ctrl+P", ""},
        {"FILE-09", "&Close", "Ctrl+W", ""},
        {"FILE-10", "Close All", "", ""},
        {"FILE-11", "E&xit", "Ctrl+Q", ""},
        // Edit
        {"EDIT-01", "&Undo", "Ctrl+Z", "undo"},
        {"EDIT-02", "&Redo", "Ctrl+Y", "redo"},
        {"EDIT-03", "Cu&t", "Ctrl+X", "cut"},
        {"EDIT-04", "&Copy", "Ctrl+C", "copy"},
        {"EDIT-05", "Copy Merged", "Ctrl+Shift+C", ""},
        {"EDIT-06", "Copy Selection", "Ctrl+Alt+Shift+C", ""},
        {"EDIT-07", "&Paste", "Ctrl+V", "paste"},
        {"EDIT-08", "Paste into New Layer", "Ctrl+Shift+V", ""},
        {"EDIT-09", "Paste into New Image", "Ctrl+Alt+V", ""},
        {"EDIT-10-REPLACE", "Replace", "", ""},
        {"EDIT-10-UNION", "Union", "", ""},
        {"EDIT-10-EXCLUDE", "Exclude", "", ""},
        {"EDIT-10-INTERSECT", "Intersect", "", ""},
        {"EDIT-10-XOR", "Invert (XOR)", "", ""},
        {"EDIT-11", "Select &All", "Ctrl+A", ""},
        {"EDIT-12", "&Deselect All", "Ctrl+D", "deselect"},
        {"EDIT-13", "&Erase Selection", "Del", "delete"},
        {"EDIT-14", "&Fill Selection", "Backspace", ""},
        {"EDIT-15", "&Invert Selection", "Ctrl+I", ""},
                        {"EDIT-17-SAVE", "Save Current Palette As…", "", ""},
        {"EDIT-17-RESET", "Reset to Default Palette", "", ""},
        {"EDIT-17-FOLDER", "Open Palettes Folder…", "", ""},
        // View
        {"VIEW-01", "Zoom &In", "Ctrl++", "plus"},
        {"VIEW-02", "Zoom &Out", "Ctrl+-", "minus"},
        {"VIEW-03", "Zoom to &Window", "Ctrl+B", ""},
        {"VIEW-04", "Zoom to Selection", "Ctrl+Shift+B", ""},
        {"VIEW-05", "&Actual Size", "Ctrl+0", ""},
        {"VIEW-06", "&Pixel Grid", "Ctrl+'", "grid", true},
        {"VIEW-07", "&Rulers", "Ctrl+Alt+R", "rulers", true},
        {"VIEW-08-PX", "Pixels", "", "", true},
        {"VIEW-08-IN", "Inches", "", "", true},
        {"VIEW-08-CM", "Centimeters", "", "", true},
        {"VIEW-09", "Full Screen", "F11", "", true}, // shortcut ⚠︎ Linux convention
        {"WIN-RESET", "Reset Window Positions", "", "reset"},
        // Image
        {"IMG-01", "Crop to Se&lection", "Ctrl+Shift+X", "crop"},
                {"IMG-03", "&Resize…", "Ctrl+R", "resize"},
        {"IMG-04", "Canvas Si&ze…", "Ctrl+Shift+R", "canvasSize"},
        {"IMG-05", "Flip &Horizontal", "", "flipH"},
        {"IMG-06", "Flip &Vertical", "", "flipV"},
        {"IMG-07", "Rotate 90° Clockwise", "Ctrl+H", "rotateCW"},
        {"IMG-08", "Rotate 90° Counter-clockwise", "Ctrl+G", "rotateCCW"},
        {"IMG-09", "Rotate 180°", "Ctrl+J", "rotate180"},
        {"IMG-11", "Color Profile…", "", "winColors"},
        {"IMG-10", "&Flatten", "Ctrl+Shift+F", "merge"},
        // Layers
        {"LAY-01", "&Add New Layer", "Ctrl+Shift+N", "layerAdd"},
        {"LAY-02", "&Delete Layer", "Ctrl+Shift+Del", "delete"},
        {"LAY-03", "D&uplicate Layer", "Ctrl+Shift+D", "copy"},
        {"LAY-04", "&Merge Layer Down", "Ctrl+M", "merge"},
        {"LAY-12", "Toggle Layer Visibility", "Ctrl+,", "eye"},
        {"LAY-05", "&Import from File…", "", "import"},
        {"LAY-06", "Flip Horizontal", "", "flipH"},
        {"LAY-07", "Flip Vertical", "", "flipV"},
        {"LAY-13", "Rotate 180°", "", "rotate180"},
        {"LAY-08", "Rotate / Zoom…", "Ctrl+Shift+Z", "zoom"},
        {"LAY-09", "Layer &Properties…", "F4", "properties"},
        {"LAY-14", "Go to Top Layer", "Ctrl+Alt+PgUp", ""},
        {"LAY-15", "Go to Layer Above", "Alt+PgUp", ""},
        {"LAY-16", "Go to Layer Below", "Alt+PgDown", ""},
        {"LAY-17", "Go to Bottom Layer", "Ctrl+Alt+PgDown", ""},
        {"LAY-18", "Move Layer to Top", "Ctrl+Alt+Shift+PgUp", ""},
        {"LAY-10", "Move Layer Up", "Alt+Shift+PgUp", "arrowUp"},
        {"LAY-11", "Move Layer Dow&n", "Alt+Shift+PgDown", "arrowDown"},
        {"LAY-19", "Move Layer to Bottom", "Ctrl+Alt+Shift+PgDown", ""},
        {"FX-MISC-01", "Repeat", "Ctrl+F", ""},
        // Windows & Help (title bar)
        {"WIN-TOOLS", "Tools", "F5", "winTools", true},
        {"WIN-HIST", "History", "F6", "winHistory", true},
        {"WIN-LAYERS", "Layers", "F7", "winLayers", true},
        {"WIN-COLORS", "Colors", "F8", "winColors", true},
        {"WIN-SETTINGS", "Settings…", "", "settings"},
        {"HELP-01", "Help", "F1", "help"},
        {"HELP-NEWS", "What's New …", "", ""},
        {"DLG-ABOUT", "About Zenolith…", "", ""},
        };
        // Adjustments and effects from the original's catalog (zen_effects)
        for (const effects::CatalogEntry& e : effects::effectCatalog()) {
            // Translated when the action is created
            specs.push_back({QString::fromStdString(e.inventoryId), QString::fromStdString(e.name),
                             QString::fromStdString(e.shortcut), {}, false, e.hasDialog});
        }
        return specs;
    }();
    return kSpecs;
}

const std::vector<MenuSpec>& ActionCatalog::menuSpecs() {
    static const std::vector<MenuSpec> kMenus = {
        // Structure, texts and order as in the original 5.2 (parity audit, phase 7)
        {"&File",
         {act("FILE-01"), act("FILE-02"), sub("Open Recent", {act("FILE-03-CLEAR")}),
          sub("Acquire", {act("FILE-04")}), sep(), act("FILE-05"), act("FILE-06"), act("FILE-07"), sep(),
          act("FILE-08"), sep(), act("FILE-09"), sep(), act("FILE-11")}},
        {"&Edit",
         {act("EDIT-01"), act("EDIT-02"), sep(), act("EDIT-03"), act("EDIT-04"), act("EDIT-05"), act("EDIT-07"),
          act("EDIT-08"), act("EDIT-09"), sep(), act("EDIT-06"),
          sub("Paste Selection",
              {act("EDIT-10-REPLACE"), act("EDIT-10-UNION"), act("EDIT-10-EXCLUDE"), act("EDIT-10-INTERSECT"),
               act("EDIT-10-XOR")}),
          sep(), act("EDIT-13"), act("EDIT-14"), act("EDIT-15"), act("EDIT-11"), act("EDIT-12")}},
        {"&View",
         {act("VIEW-01"), act("VIEW-02"), act("VIEW-03"), act("VIEW-04"), act("VIEW-05"), sep(), act("VIEW-06"),
          act("VIEW-07"), sep(), act("VIEW-08-PX"), act("VIEW-08-IN"), act("VIEW-08-CM"), sep(),
          // DEVIATION: additional (Linux): full screen
          act("VIEW-09")}},
        {"&Image",
         {act("IMG-01"), act("IMG-03"), act("IMG-04"), sep(), act("IMG-05"), act("IMG-06"), sep(), act("IMG-07"),
          act("IMG-08"), act("IMG-09"), sep(), act("IMG-11"), sep(), act("IMG-10")}},
        {"&Layers",
         {act("LAY-01"), act("LAY-02"), act("LAY-03"), act("LAY-04"), act("LAY-12"), sep(), act("LAY-05"), sep(),
          act("LAY-06"), act("LAY-07"), act("LAY-13"), act("LAY-08"), sep(), act("LAY-14"), act("LAY-15"),
          act("LAY-16"), act("LAY-17"), sep(), act("LAY-18"), act("LAY-10"), act("LAY-11"), act("LAY-19"), sep(),
          act("LAY-09")}},
        {"&Adjustments", effectMenuItems("Adjustments")},
        {"Effe&cts", [] {
             std::vector<MenuItemSpec> items = {act("FX-MISC-01"), sep()};
             for (const std::string& category : effects::effectCategories()) {
                 items.push_back(sub(QString::fromStdString(category), effectMenuItems(category)));
             }
             return items;
         }()},
    };
    return kMenus;
}

ActionCatalog::ActionCatalog(QWidget* window, std::vector<ExtraAction> extra)
    : QObject(window), m_extra(std::move(extra)), m_window(window) {
    std::vector<ActionSpec> specs = actionSpecs();
    for (const ExtraAction& e : m_extra) {
        // A plugin cannot take a shortcut Zenolith already uses.
        ActionSpec spec = e.spec;
        if (std::ranges::any_of(specs, [&](const ActionSpec& s) {
                return !spec.shortcut.isEmpty() && QKeySequence(s.shortcut) == QKeySequence(spec.shortcut);
            })) {
            spec.shortcut.clear();
        }
        specs.push_back(spec);
    }
    for (const ActionSpec& spec : specs) {
        const QByteArray id = spec.id.toUtf8(); // context: one action may need its own wording
        auto* a = new QAction(spec.opensDialog ? tx("%1…").arg(tx(spec.text, id.constData())) : tx(spec.text, id.constData()), this);
        a->setObjectName(spec.id);
        a->setProperty("englishText", QString(spec.text).remove(u'&')); // for crash reports
        if (!spec.shortcut.isEmpty()) {
            a->setShortcut(QKeySequence(spec.shortcut));
            // Application-wide so shortcuts also work while an undocked tool window is active
            // (as in the original). Modal dialogs still block them.
            a->setShortcutContext(Qt::ApplicationShortcut);
        }
        if (!spec.icon.isEmpty()) {
            a->setIcon(lineIcon(spec.icon));
        }
        a->setCheckable(spec.checkable);
        a->setEnabled(false);
        // Register actions on the window so shortcuts work even without a visible menu.
        window->addAction(a);
        m_actions.insert(spec.id, a);
    }
}

QAction* ActionCatalog::action(const QString& id) const {
    QAction* a = m_actions.value(id);
    Q_ASSERT_X(a, "ActionCatalog::action", qPrintable(id));
    return a;
}

void ActionCatalog::bind(const QString& id, std::function<void()> handler) {
    QAction* a = action(id);
    connect(a, &QAction::triggered, this, [a, handler = std::move(handler)] {
        crash::recordAction(QStringLiteral("%1 %2").arg(a->objectName(), a->property("englishText").toString()));
        handler();
    });
    m_bound.insert(id, true);
    a->setEnabled(true);
}

void ActionCatalog::setAvailable(const QString& id, bool available) {
    if (isBound(id)) {
        action(id)->setEnabled(available);
    }
}

void ActionCatalog::addItems(QMenu* menu, const std::vector<MenuItemSpec>& items) const {
    for (const MenuItemSpec& item : items) {
        switch (item.kind) {
        case MenuItemSpec::Kind::Action:
            menu->addAction(action(item.actionId));
            break;
        case MenuItemSpec::Kind::Separator:
            menu->addSeparator();
            break;
        case MenuItemSpec::Kind::Submenu: {
            QMenu* sub = menu->addMenu(tx(item.title));
            sub->setObjectName(item.title);
            addItems(sub, item.items);
            if (item.title == QStringLiteral("Open Recent")) {
                connect(sub, &QMenu::aboutToShow, sub, [this, sub] {
                    sub->clear();
                    const QStringList files = m_recentList ? m_recentList() : QStringList();
                    int n = 1;
                    for (const QString& file : files) {
                        const QString label = QStringLiteral("&%1  %2").arg(n++ % 10).arg(QFileInfo(file).fileName());
                        QAction* a = sub->addAction(label);
                        a->setToolTip(file);
                        a->setStatusTip(file);
                        connect(a, &QAction::triggered, a, [this, file] {
                            if (m_recentOpen) {
                                m_recentOpen(file);
                            }
                        });
                    }
                    if (files.isEmpty()) { // as in the original 5.2

                        sub->addAction(tx("(None)"))->setEnabled(false);
                        return;
                    }
                    sub->addSeparator();
                    sub->addAction(action(QStringLiteral("FILE-03-CLEAR")));
                });
            }
            break;
        }
        }
    }
}

void ActionCatalog::setRecentFiles(std::function<QStringList()> list, std::function<void(const QString&)> open) {
    m_recentList = std::move(list);
    m_recentOpen = std::move(open);
}

void ActionCatalog::populateMenuBar(QMenuBar* bar) const {
    for (const MenuSpec& spec : menuSpecs()) {
        QMenu* menu = bar->addMenu(tx(spec.title));
        menu->setObjectName(QString(spec.title).remove(u'&'));
        addItems(menu, spec.items);
    }
    addExtraItems(bar);
}

void ActionCatalog::addExtraItems(QMenuBar* bar) const {
    auto child = [](QWidget* parent, const QString& name) -> QMenu* {
        for (QMenu* m : parent->findChildren<QMenu*>(Qt::FindDirectChildrenOnly)) {
            if (m->objectName() == name) {
                return m;
            }
        }
        return nullptr;
    };
    // Entries of plugins come after Zenolith's own, separated by a line.
    auto separate = [](QMenu* menu) {
        if (!menu->property("pluginMenu").toBool() && !menu->property("pluginSeparator").toBool() && !menu->isEmpty()) {
            menu->addSeparator();
            menu->setProperty("pluginSeparator", true);
        }
    };
    for (const ExtraAction& e : m_extra) {
        for (const QString& path : e.menus) {
            const QStringList parts = path.split(u'/', Qt::SkipEmptyParts);
            if (parts.isEmpty()) {
                continue;
            }
            QMenu* menu = child(bar, parts[0]);
            if (!menu) {
                menu = bar->addMenu(tx(parts[0]));
                menu->setObjectName(parts[0]);
                menu->setProperty("pluginMenu", true);
            }
            if (parts.size() > 1) {
                QMenu* sub = child(menu, parts[1]);
                if (!sub) {
                    separate(menu);
                    sub = menu->addMenu(tx(parts[1]));
                    sub->setObjectName(parts[1]);
                    sub->setProperty("pluginMenu", true);
                }
                menu = sub;
            }
            separate(menu);
            menu->addAction(action(e.spec.id));
        }
    }
}

QMenu* ActionCatalog::createHelpMenu(QWidget* parent) const {
    auto* menu = new QMenu(parent);
    menu->addAction(action(QStringLiteral("HELP-01")));
    menu->addSeparator();
    menu->addAction(action(QStringLiteral("HELP-NEWS")));
    menu->addAction(action(QStringLiteral("DLG-ABOUT")));
    return menu;
}

} // namespace zen::ui
