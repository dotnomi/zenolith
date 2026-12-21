// SPDX-License-Identifier: GPL-3.0-or-later
// What plugins add to Zenolith. Filled while plugins start (zen_plugin_init), read by the user
// interface when it builds menus, panels and the like.
#pragma once

#include <zen/core/Document.h>
#include <zen/effects/Effect.h>
#include <zen/io/FileType.h>
#include <zen/tools/Tool.h>

#include "host_table.h"

#include <QString>
#include <QStringList>

#include <functional>
#include <memory>
#include <vector>

/// A text of a plugin in the status bar.
struct zen_status_item {
    QString id; ///< full ID (contributionId)
    QString text;
    QString tooltip;
    /// Set by the status bar: shows the new text.
    std::function<void()> changed;
};

namespace zen::plugins {

/// Prefix of the IDs of everything a plugin adds ("plugin:<plugin id>/<id>"), so that they can
/// never collide with Zenolith's own.
[[nodiscard]] QString contributionId(const QString& pluginId, const QString& id);

/// A command of a plugin and where it appears.
struct Command {
    QString id;       ///< full ID (contributionId), also the ID of its action
    QString pluginId;
    QString name;
    QString icon;     ///< absolute path of an SVG, or the name of a built-in icon
    QString shortcut;
    bool needsDocument = false;
    bool opensDialog = false;
    zen_command_fn run = nullptr;
    zen_enabled_fn enabled = nullptr;
    void* user = nullptr;
    QStringList menus; ///< "Image", "Effects/Render", …
    bool commandBar = false;
    bool titleBar = false;

    void trigger() const;
    [[nodiscard]] bool isEnabled() const;
};

/// A panel or settings page of a plugin, filled by its build callback.
struct Page {
    QString id;       ///< full ID (contributionId)
    QString pluginId;
    QString title;
    QString icon;
    zen_build_fn build = nullptr;
    void* user = nullptr;
};

struct Subscription {
    zen_event_type type;
    zen_event_fn callback = nullptr;
    void* user = nullptr;
};

struct Contributions {
    std::vector<std::unique_ptr<effects::Effect>> effects;
    std::vector<std::unique_ptr<io::FileType>> fileTypes;
    std::vector<std::unique_ptr<tools::Tool>> tools;
    std::vector<Command> commands;
    std::vector<Subscription> subscriptions;
    std::vector<std::unique_ptr<zen_status_item>> statusItems;
    std::vector<Page> panels;
    std::vector<Page> settingsPages;

    /// Tells the subscribed plugins about an event (main thread).
    void dispatch(zen_event_type type, core::Document* document, const QString& text = {}) const;

    void append(Contributions&& other);
    [[nodiscard]] bool empty() const;
    /// "2 effects, 1 file format" (translated), for Settings → Plugins.
    [[nodiscard]] QString summary() const;
};

/// A file type for io::FileTypeRegistry that forwards to one of the plugins' (which they keep).
[[nodiscard]] std::unique_ptr<io::FileType> borrowFileType(const io::FileType& type);
/// Likewise for tools::ToolRegistry.
[[nodiscard]] std::unique_ptr<tools::Tool> borrowTool(tools::Tool& tool);

} // namespace zen::plugins
