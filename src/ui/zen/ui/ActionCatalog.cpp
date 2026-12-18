// SPDX-License-Identifier: GPL-3.0-or-later
#include <zen/ui/ActionCatalog.h>

#include <zen/ui/LineIcon.h>

#include <QAction>
#include <QFileInfo>
#include <QMenu>
#include <QMenuBar>
#include <QWidget>

namespace zen::ui {

namespace {

MenuItemSpec act(const char* id) { return {MenuItemSpec::Kind::Action, QString::fromLatin1(id), {}, {}}; }
MenuItemSpec sep() { return {MenuItemSpec::Kind::Separator, {}, {}, {}}; }
MenuItemSpec sub(const QString& title, std::vector<MenuItemSpec> items) {
    return {MenuItemSpec::Kind::Submenu, {}, title, std::move(items)};
}

} // namespace

const std::vector<ActionSpec>& ActionCatalog::actionSpecs() {
    // Texts and shortcuts as in the original.
    // Secondary bindings marked ⚠︎ are deliberately missing until verified against the original (P0-KEYS).
    static const std::vector<ActionSpec> kSpecs = {
        // File
        {"FILE-01", "&New…", "Ctrl+N", "new"},
        {"FILE-02", "&Open…", "Ctrl+O", "open"},
        {"FILE-03-CLEAR", "Clear List", "", ""},
        {"FILE-04", "From Scanner or Camera…", "", ""},
        {"FILE-05", "&Save", "Ctrl+S", "save"},
        {"FILE-06", "Save &As…", "Ctrl+Shift+S", ""},
        {"FILE-07", "Save All", "", ""},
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
        {"EDIT-16", "Offset Selection…", "", ""},
        {"EDIT-17-OPEN", "Open…", "", ""},
        {"EDIT-17-SAVE", "Save As…", "", ""},
        {"EDIT-17-RESET", "Reset to Default", "", ""},
        {"EDIT-17-FOLDER", "Open Palettes Folder", "", ""},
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
        {"VIEW-09", "Full Screen", "", "", true},
        {"WIN-DETACH", "Windows Outside the Main Window", "", "", true},
        // Image
        {"IMG-01", "Crop to Se&lection", "Ctrl+Shift+X", "crop"},
        {"IMG-02", "Auto Crop", "", "autoCrop"},
        {"IMG-03", "&Resize…", "Ctrl+R", "resize"},
        {"IMG-04", "Canvas Si&ze…", "Ctrl+Shift+R", "canvasSize"},
        {"IMG-05", "Flip &Horizontal", "", "flipH"},
        {"IMG-06", "Flip &Vertical", "", "flipV"},
        {"IMG-07", "Rotate 90° Clockwise", "Ctrl+H", "rotateCW"},
        {"IMG-08", "Rotate 90° Counter-clockwise", "Ctrl+G", "rotateCCW"},
        {"IMG-09", "Rotate 180°", "Ctrl+J", "rotate180"},
        {"IMG-10", "&Flatten", "Ctrl+Shift+F", ""},
        // Layers
        {"LAY-01", "&Add New Layer", "Ctrl+Shift+N", "layerAdd"},
        {"LAY-02", "&Delete Layer", "Ctrl+Shift+Del", "delete"},
        {"LAY-03", "D&uplicate Layer", "Ctrl+Shift+D", "copy"},
        {"LAY-04", "&Merge Layer Down", "Ctrl+M", "merge"},
        {"LAY-05", "&Import from File…", "", "import"},
        {"LAY-06", "Flip Layer Horizontal", "", "flipH"},
        {"LAY-07", "Flip Layer Vertical", "", "flipV"},
        {"LAY-08", "Rotate / Zoom…", "Ctrl+Shift+Z", "rotateCW"},
        {"LAY-09", "Layer &Properties…", "F4", "properties"},
        {"LAY-10", "Move Layer &Up", "", "arrowUp"},
        {"LAY-11", "Move Layer Dow&n", "", "arrowDown"},
        // Adjustments
        {"ADJ-01", "Auto-Level", "Ctrl+Shift+L", ""},
        {"ADJ-02", "Black and White", "Ctrl+Shift+G", ""},
        {"ADJ-03", "Brightness / Contrast…", "", ""},
        {"ADJ-04", "Curves…", "Ctrl+Shift+M", ""},
        {"ADJ-05", "Hue / Saturation…", "Ctrl+Shift+U", ""},
        {"ADJ-06", "Invert Colors", "Ctrl+Shift+I", ""},
        {"ADJ-07", "Levels…", "Ctrl+L", ""},
        {"ADJ-08", "Posterize…", "Ctrl+Shift+P", ""},
        {"ADJ-09", "Sepia", "Ctrl+Shift+E", ""},
        // Effects
        {"FX-MISC-01", "Repeat Last Effect", "Ctrl+F", ""},
        {"FX-ART-01", "Ink Sketch…", "", ""},
        {"FX-ART-02", "Oil Painting…", "", ""},
        {"FX-ART-03", "Pencil Sketch…", "", ""},
        {"FX-BLUR-01", "Bokeh…", "", ""},
        {"FX-BLUR-02", "Fragment…", "", ""},
        {"FX-BLUR-03", "Gaussian Blur…", "", ""},
        {"FX-BLUR-04", "Motion Blur…", "", ""},
        {"FX-BLUR-05", "Radial Blur…", "", ""},
        {"FX-BLUR-06", "Surface Blur…", "", ""},
        {"FX-BLUR-07", "Unfocus…", "", ""},
        {"FX-BLUR-08", "Zoom Blur…", "", ""},
        {"FX-DIST-01", "Bulge…", "", ""},
        {"FX-DIST-02", "Dents…", "", ""},
        {"FX-DIST-03", "Frosted Glass…", "", ""},
        {"FX-DIST-04", "Pixelate…", "", ""},
        {"FX-DIST-05", "Polar Inversion…", "", ""},
        {"FX-DIST-06", "Tile Reflection…", "", ""},
        {"FX-DIST-07", "Twist…", "", ""},
        {"FX-NOISE-01", "Add Noise…", "", ""},
        {"FX-NOISE-02", "Median…", "", ""},
        {"FX-NOISE-03", "Reduce Noise…", "", ""},
        {"FX-OBJ-01", "Align Object…", "", ""},
        {"FX-OBJ-02", "Drop Shadow…", "", ""},
        {"FX-OBJ-03", "Object Outline…", "", ""},
        {"FX-PHOTO-01", "Glow…", "", ""},
        {"FX-PHOTO-02", "Red Eye Removal…", "", ""},
        {"FX-PHOTO-03", "Sharpen…", "", ""},
        {"FX-PHOTO-04", "Soften Portrait…", "", ""},
        {"FX-PHOTO-05", "Vignette…", "", ""},
        {"FX-REND-01", "Clouds…", "", ""},
        {"FX-REND-02", "Julia Fractal…", "", ""},
        {"FX-REND-03", "Mandelbrot Fractal…", "", ""},
        {"FX-REND-04", "Voronoi Diagram…", "", ""},
        {"FX-STYL-01", "Edge Detect…", "", ""},
        {"FX-STYL-02", "Emboss…", "", ""},
        {"FX-STYL-03", "Outline…", "", ""},
        {"FX-STYL-04", "Relief…", "", ""},
        // Windows & Help (title bar)
        {"WIN-TOOLS", "Tools", "F5", "winTools", true},
        {"WIN-HIST", "History", "F6", "winHistory", true},
        {"WIN-LAYERS", "Layers", "F7", "winLayers", true},
        {"WIN-COLORS", "Colors", "F8", "winColors", true},
        {"WIN-SETTINGS", "Settings…", "", "settings"},
        {"HELP-01", "Help", "F1", "help"},
        {"DLG-ABOUT", "About Zenolith…", "", ""},
    };
    return kSpecs;
}

const std::vector<MenuSpec>& ActionCatalog::menuSpecs() {
    static const std::vector<MenuSpec> kMenus = {
        {"&File",
         {act("FILE-01"), act("FILE-02"), sub("Open Recent", {act("FILE-03-CLEAR")}),
          sub("Acquire", {act("FILE-04")}), sep(), act("FILE-05"), act("FILE-06"), act("FILE-07"), sep(),
          act("FILE-08"), sep(), act("FILE-09"), act("FILE-10"), sep(), act("FILE-11")}},
        {"&Edit",
         {act("EDIT-01"), act("EDIT-02"), sep(), act("EDIT-03"), act("EDIT-04"), act("EDIT-05"), act("EDIT-06"),
          act("EDIT-07"), act("EDIT-08"), act("EDIT-09"),
          sub("Paste Selection",
              {act("EDIT-10-REPLACE"), act("EDIT-10-UNION"), act("EDIT-10-EXCLUDE"), act("EDIT-10-INTERSECT"),
               act("EDIT-10-XOR")}),
          sep(), act("EDIT-11"), act("EDIT-12"), sep(), act("EDIT-13"), act("EDIT-14"), act("EDIT-15"),
          act("EDIT-16"), sep(),
          sub("Palette", {act("EDIT-17-OPEN"), act("EDIT-17-SAVE"), act("EDIT-17-RESET"), act("EDIT-17-FOLDER")})}},
        {"&View",
         {act("VIEW-01"), act("VIEW-02"), act("VIEW-03"), act("VIEW-04"), act("VIEW-05"), sep(), act("VIEW-06"),
          act("VIEW-07"), sub("Units", {act("VIEW-08-PX"), act("VIEW-08-IN"), act("VIEW-08-CM")}), sep(),
          act("VIEW-09"), act("WIN-DETACH")}},
        {"&Image",
         {act("IMG-01"), act("IMG-02"), sep(), act("IMG-03"), act("IMG-04"), sep(), act("IMG-05"), act("IMG-06"), sep(),
          act("IMG-07"), act("IMG-08"), act("IMG-09"), sep(), act("IMG-10")}},
        {"&Layers",
         {act("LAY-01"), act("LAY-02"), act("LAY-03"), act("LAY-04"), act("LAY-05"), sep(), act("LAY-06"),
          act("LAY-07"), act("LAY-08"), sep(), act("LAY-09"), sep(), act("LAY-10"), act("LAY-11")}},
        {"&Adjustments",
         {act("ADJ-01"), act("ADJ-02"), act("ADJ-03"), act("ADJ-04"), act("ADJ-05"), act("ADJ-06"), act("ADJ-07"),
          act("ADJ-08"), act("ADJ-09")}},
        {"Effe&cts",
         {act("FX-MISC-01"), sep(),
          sub("Artistic", {act("FX-ART-01"), act("FX-ART-02"), act("FX-ART-03")}),
          sub("Blurs", {act("FX-BLUR-01"), act("FX-BLUR-02"), act("FX-BLUR-03"), act("FX-BLUR-04"), act("FX-BLUR-05"),
                        act("FX-BLUR-06"), act("FX-BLUR-07"), act("FX-BLUR-08")}),
          sub("Distort", {act("FX-DIST-01"), act("FX-DIST-02"), act("FX-DIST-03"), act("FX-DIST-04"), act("FX-DIST-05"),
                          act("FX-DIST-06"), act("FX-DIST-07")}),
          sub("Noise", {act("FX-NOISE-01"), act("FX-NOISE-02"), act("FX-NOISE-03")}),
          sub("Object", {act("FX-OBJ-01"), act("FX-OBJ-02"), act("FX-OBJ-03")}),
          sub("Photo", {act("FX-PHOTO-01"), act("FX-PHOTO-02"), act("FX-PHOTO-03"), act("FX-PHOTO-04"),
                        act("FX-PHOTO-05")}),
          sub("Render", {act("FX-REND-01"), act("FX-REND-02"), act("FX-REND-03"), act("FX-REND-04")}),
          sub("Stylize", {act("FX-STYL-01"), act("FX-STYL-02"), act("FX-STYL-03"), act("FX-STYL-04")})}},
    };
    return kMenus;
}

ActionCatalog::ActionCatalog(QWidget* window) : QObject(window), m_window(window) {
    for (const ActionSpec& spec : actionSpecs()) {
        auto* a = new QAction(spec.text, this);
        a->setObjectName(spec.id);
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
    connect(a, &QAction::triggered, this, [handler = std::move(handler)] { handler(); });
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
            QMenu* sub = menu->addMenu(item.title);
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
                    if (files.isEmpty()) {
                        sub->addAction(QStringLiteral("(Empty)"))->setEnabled(false);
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
        addItems(bar->addMenu(spec.title), spec.items);
    }
}

QMenu* ActionCatalog::createHelpMenu(QWidget* parent) const {
    auto* menu = new QMenu(parent);
    menu->addAction(action(QStringLiteral("HELP-01")));
    menu->addSeparator();
    menu->addAction(action(QStringLiteral("DLG-ABOUT")));
    return menu;
}

} // namespace zen::ui
