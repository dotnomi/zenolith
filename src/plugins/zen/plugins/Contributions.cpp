// SPDX-License-Identifier: GPL-3.0-or-later
#include <zen/plugins/Contributions.h>

#include <QCoreApplication>
#include <QStringList>

namespace zen::plugins {

namespace {

QString tx(const char* text) { return QCoreApplication::translate("zen", text); }

void count(QStringList& parts, std::size_t n, const char* one, const char* many) {
    if (n == 1) {
        parts << tx(one);
    } else if (n > 1) {
        parts << tx(many).arg(n);
    }
}

template <typename T>
void move(std::vector<T>& to, std::vector<T>& from) {
    for (T& item : from) {
        to.push_back(std::move(item));
    }
    from.clear();
}

} // namespace

QString contributionId(const QString& pluginId, const QString& id) {
    return QStringLiteral("plugin:%1/%2").arg(pluginId, id);
}

void Command::trigger() const {
    if (run) {
        run(user);
    }
}

bool Command::isEnabled() const { return !enabled || enabled(user) != 0; }

void Contributions::append(Contributions&& other) {
    move(effects, other.effects);
    move(fileTypes, other.fileTypes);
    move(tools, other.tools);
    move(commands, other.commands);
    move(subscriptions, other.subscriptions);
    move(statusItems, other.statusItems);
    move(panels, other.panels);
    move(settingsPages, other.settingsPages);
}

bool Contributions::empty() const {
    return effects.empty() && fileTypes.empty() && tools.empty() && commands.empty() && subscriptions.empty() &&
           statusItems.empty() && panels.empty() && settingsPages.empty();
}

void Contributions::dispatch(zen_event_type type, core::Document* document, const QString& text) const {
    const QByteArray utf8 = text.toUtf8();
    zen_event event{};
    event.size = sizeof(zen_event);
    event.type = type;
    event.document = reinterpret_cast<zen_document*>(document);
    event.text = text.isNull() ? nullptr : utf8.constData();
    for (const Subscription& s : subscriptions) {
        if (s.type == type && s.callback) {
            s.callback(s.user, &event);
        }
    }
}

/// Marks a text for translation (tools/scripts/update_translations.py) without translating it here.
constexpr const char* trNoop(const char* text) { return text; }

QString Contributions::summary() const {
    QStringList parts;
    std::size_t adjustments = 0;
    for (const auto& effect : effects) {
        adjustments += effect->info().category == "Adjustments" ? 1 : 0;
    }
    count(parts, adjustments, trNoop("1 adjustment"), trNoop("%1 adjustments"));
    count(parts, effects.size() - adjustments, trNoop("1 effect"), trNoop("%1 effects"));
    count(parts, fileTypes.size(), trNoop("1 file type"), trNoop("%1 file types"));
    count(parts, tools.size(), trNoop("1 tool"), trNoop("%1 tools"));
    count(parts, commands.size(), trNoop("1 command"), trNoop("%1 commands"));
    count(parts, statusItems.size(), trNoop("1 status bar item"), trNoop("%1 status bar items"));
    count(parts, panels.size(), trNoop("1 panel"), trNoop("%1 panels"));
    count(parts, settingsPages.size(), trNoop("1 settings page"), trNoop("%1 settings pages"));
    return parts.join(QStringLiteral(", "));
}

} // namespace zen::plugins
