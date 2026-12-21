// SPDX-License-Identifier: GPL-3.0-or-later
// Settings, translations, commands, events and status bar items of plugins.
#include "Host.h"

#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSettings>

namespace zen::plugins::host {

namespace {

QString g_language = QStringLiteral("en"); // the source language until the user interface sets one

QString settingsKey(const zen_plugin* plugin, const char* key) {
    return QStringLiteral("plugin-settings/%1/%2").arg(QString::fromUtf8(plugin->id), fromC(key));
}

bool validKey(const zen_plugin* plugin, const char* key) { return plugin && key && *key && !std::strchr(key, '/'); }

const char* keep(zen_plugin* plugin, const QByteArray& slot, const QByteArray& value) {
    QByteArray& stored = plugin->strings[slot];
    stored = value;
    return stored.constData();
}

// --- Basics -------------------------------------------------------------------------------------

const char* language() {
    static QByteArray code;
    code = currentLanguage().toUtf8();
    return code.constData();
}

/// Translations of a plugin: translations/<language>.json, read once.
const QHash<QString, QString>& translations(zen_plugin* plugin) {
    static QHash<const zen_plugin*, QHash<QString, QString>> cache;
    static QHash<const zen_plugin*, QString> cachedLanguage;
    const QString lang = currentLanguage();
    if (!cache.contains(plugin) || cachedLanguage.value(plugin) != lang) {
        QHash<QString, QString> map;
        QFile file(QDir(QString::fromUtf8(plugin->directory)).filePath(QStringLiteral("translations/%1.json").arg(lang)));
        if (file.open(QIODevice::ReadOnly)) {
            const QJsonObject object = QJsonDocument::fromJson(file.readAll()).object();
            for (auto it = object.begin(); it != object.end(); ++it) {
                if (it.value().isString()) {
                    map.insert(it.key(), it.value().toString());
                }
            }
        }
        cache.insert(plugin, map);
        cachedLanguage.insert(plugin, lang);
    }
    return cache[plugin];
}

const char* translate(zen_plugin* plugin, const char* text) {
    if (!plugin || !text) {
        return text;
    }
    const QString translated = translations(plugin).value(QString::fromUtf8(text));
    if (translated.isEmpty()) {
        return text;
    }
    return keep(plugin, QByteArray("tr:") + text, translated.toUtf8());
}

const char* settingString(zen_plugin* plugin, const char* key, const char* fallback) {
    if (!validKey(plugin, key)) {
        return fallback;
    }
    const QVariant value = QSettings().value(settingsKey(plugin, key));
    if (!value.isValid()) {
        return fallback;
    }
    return keep(plugin, QByteArray("setting:") + key, value.toString().toUtf8());
}

void setSettingString(zen_plugin* plugin, const char* key, const char* value) {
    if (!validKey(plugin, key)) {
        return;
    }
    QSettings settings;
    if (value) {
        settings.setValue(settingsKey(plugin, key), QString::fromUtf8(value));
    } else {
        settings.remove(settingsKey(plugin, key));
    }
}

double settingNumber(zen_plugin* plugin, const char* key, double fallback) {
    if (!validKey(plugin, key)) {
        return fallback;
    }
    bool ok = false;
    const double value = QSettings().value(settingsKey(plugin, key)).toDouble(&ok);
    return ok ? value : fallback;
}

void setSettingNumber(zen_plugin* plugin, const char* key, double value) {
    if (validKey(plugin, key)) {
        QSettings().setValue(settingsKey(plugin, key), value);
    }
}

// --- Commands -----------------------------------------------------------------------------------

Command* findCommand(zen_plugin* plugin, const char* id, const char* function) {
    if (!canRegister(plugin, function)) {
        return nullptr;
    }
    const QString full = contributionId(QString::fromUtf8(plugin->id), fromC(id));
    for (Command& c : plugin->pending->commands) {
        if (c.id == full) {
            return &c;
        }
    }
    warn(plugin, QStringLiteral("%1: there is no command %2").arg(QLatin1String(function), fromC(id)));
    return nullptr;
}

int32_t registerCommand(zen_plugin* plugin, const zen_command_desc* source) {
    if (!canRegister(plugin, "zen_register_command")) {
        return -1;
    }
    zen_command_desc desc;
    if (!copyDesc(plugin, source, ZEN_SIZE_UP_TO(zen_command_desc, user), &desc, "zen_register_command")) {
        return -1;
    }
    if (!desc.id || !*desc.id || !desc.name || !*desc.name || !desc.run) {
        warn(plugin, QStringLiteral("zen_register_command: id, name and run are required"));
        return -1;
    }
    Command c;
    c.id = contributionId(QString::fromUtf8(plugin->id), fromC(desc.id));
    for (const Command& existing : plugin->pending->commands) {
        if (existing.id == c.id) {
            warn(plugin, QStringLiteral("zen_register_command: the ID %1 is used twice").arg(fromC(desc.id)));
            return -1;
        }
    }
    c.pluginId = QString::fromUtf8(plugin->id);
    c.name = fromC(desc.name);
    c.icon = iconPath(plugin, desc.icon);
    c.shortcut = fromC(desc.shortcut);
    c.needsDocument = desc.needs_document != 0;
    c.opensDialog = desc.opens_dialog != 0;
    c.run = desc.run;
    c.enabled = desc.enabled;
    c.user = desc.user;
    plugin->pending->commands.push_back(std::move(c));
    return 0;
}

int32_t addMenuItem(zen_plugin* plugin, const char* command, const char* menu) {
    Command* c = findCommand(plugin, command, "zen_add_menu_item");
    const QStringList path = fromC(menu).split(u'/', Qt::SkipEmptyParts);
    if (!c || path.isEmpty() || path.size() > 2) {
        return -1;
    }
    c->menus << path.join(u'/');
    return 0;
}

int32_t addButton(zen_plugin* plugin, const char* command, bool titleBar) {
    Command* c = findCommand(plugin, command, titleBar ? "zen_add_title_bar_button" : "zen_add_command_bar_button");
    if (!c) {
        return -1;
    }
    if (c->icon.isEmpty()) {
        warn(plugin, QStringLiteral("a button needs a command with an icon (%1)").arg(fromC(command)));
        return -1;
    }
    (titleBar ? c->titleBar : c->commandBar) = true;
    return 0;
}

int32_t addCommandBarButton(zen_plugin* plugin, const char* command) { return addButton(plugin, command, false); }
int32_t addTitleBarButton(zen_plugin* plugin, const char* command) { return addButton(plugin, command, true); }

// --- Events and status bar ----------------------------------------------------------------------

int32_t subscribe(zen_plugin* plugin, zen_event_type type, zen_event_fn callback, void* user) {
    if (!plugin || !callback || type < ZEN_EVENT_DOCUMENT_OPENED || type > ZEN_EVENT_COLORS_CHANGED) {
        warn(plugin, QStringLiteral("zen_subscribe: unknown event or no callback"));
        return -1;
    }
    Subscription s{type, callback, user};
    if (plugin->pending) {
        plugin->pending->subscriptions.push_back(s);
    } else if (plugin->contributions) {
        plugin->contributions->subscriptions.push_back(s);
    } else {
        return -1;
    }
    return 0;
}

zen_status_item* addStatusItem(zen_plugin* plugin, const char* id) {
    if (!canRegister(plugin, "zen_add_status_item") || !id || !*id) {
        return nullptr;
    }
    const QString full = contributionId(QString::fromUtf8(plugin->id), fromC(id));
    for (const auto& item : plugin->pending->statusItems) {
        if (item->id == full) {
            return nullptr;
        }
    }
    auto item = std::make_unique<zen_status_item>();
    item->id = full;
    plugin->pending->statusItems.push_back(std::move(item));
    return plugin->pending->statusItems.back().get();
}

void setStatusText(zen_status_item* item, const char* text, const char* tooltip) {
    if (!item) {
        return;
    }
    item->text = fromC(text);
    item->tooltip = fromC(tooltip);
    if (item->changed) {
        item->changed();
    }
}

// --- Panels and settings pages ------------------------------------------------------------------

template <typename Desc>
int32_t registerPage(zen_plugin* plugin, const Desc* source, const char* function, bool panel) {
    if (!canRegister(plugin, function)) {
        return -1;
    }
    Desc desc;
    if (!copyDesc(plugin, source, ZEN_SIZE_UP_TO(Desc, user), &desc, function)) {
        return -1;
    }
    if (!desc.id || !*desc.id || !desc.title || !*desc.title || !desc.build || (panel && (!desc.icon || !*desc.icon))) {
        warn(plugin, QStringLiteral("%1: id, title, build%2 are required")
                         .arg(QLatin1String(function), panel ? QStringLiteral(" and icon") : QString()));
        return -1;
    }
    std::vector<Page>& list = panel ? plugin->pending->panels : plugin->pending->settingsPages;
    Page page;
    page.id = contributionId(QString::fromUtf8(plugin->id), fromC(desc.id));
    for (const Page& existing : list) {
        if (existing.id == page.id) {
            warn(plugin, QStringLiteral("%1: the ID %2 is used twice").arg(QLatin1String(function), fromC(desc.id)));
            return -1;
        }
    }
    page.pluginId = QString::fromUtf8(plugin->id);
    page.title = fromC(desc.title);
    page.icon = iconPath(plugin, desc.icon);
    page.build = desc.build;
    page.user = desc.user;
    list.push_back(std::move(page));
    return 0;
}

int32_t registerPanel(zen_plugin* plugin, const zen_panel_desc* desc) {
    return registerPage(plugin, desc, "zen_register_panel", true);
}

int32_t registerSettingsPage(zen_plugin* plugin, const zen_settings_page_desc* desc) {
    return registerPage(plugin, desc, "zen_register_settings_page", false);
}

} // namespace

void setLanguage(const QString& code) { g_language = code; }

QString currentLanguage() {
    return g_language;
}

void fillCommands(zen_host_table& t) {
    t.zen_language = language;
    t.zen_tr = translate;
    t.zen_setting_string = settingString;
    t.zen_set_setting_string = setSettingString;
    t.zen_setting_number = settingNumber;
    t.zen_set_setting_number = setSettingNumber;
    t.zen_register_command = registerCommand;
    t.zen_add_menu_item = addMenuItem;
    t.zen_add_command_bar_button = addCommandBarButton;
    t.zen_add_title_bar_button = addTitleBarButton;
    t.zen_subscribe = subscribe;
    t.zen_add_status_item = addStatusItem;
    t.zen_status_item_set_text = setStatusText;
    t.zen_register_panel = registerPanel;
    t.zen_register_settings_page = registerSettingsPage;
}

} // namespace zen::plugins::host
