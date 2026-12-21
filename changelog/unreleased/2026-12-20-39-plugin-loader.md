---
type: new
title: Plugins extend Zenolith
title_de: Plugins erweitern Zenolith
---
Plugins can now add to Zenolith: adjustments and effects with their own dialogs, file formats for
Open and Save As, tools, commands in the menus, the command bar and the title bar, windows,
dialogs, settings pages and entries in the status bar. Plugins don't change what Zenolith itself
shows; their windows and dialogs are made from Zenolith's own building blocks, so they fit every
theme.

**Settings → Plugins** lists the plugins with their state and what they add, turns each one on or
off and explains why a plugin could not be loaded. **Install Plugin…** installs a `.zenplugin`
file and **Remove** takes a plugin away again. **Install from Repository…** installs plugins from
catalogs: the official one, whose plugins the maintainers of Zenolith review, version by version,
and others you add. A plugin from a catalog is only updated to versions that catalog approved,
plugins whose source code is not public are marked, and versions a catalog withdraws are no longer
loaded. You can also type in the GitHub repository of a plugin to install its newest release
without a review. With the update check turned on, Zenolith also tells you about new versions of
your plugins. If Zenolith crashes while a plugin is running, that plugin is turned off at the next
start. Plugins that use parts of the plugin API that are about to be removed are marked, with what
to use instead.

The SDK in `sdk/` explains how to write a plugin and contains an example that doubles as the
template for a plugin repository; plugins may use any license. Start with `--no-plugins` to leave
them out.
<!-- de -->
Plugins können Zenolith jetzt erweitern: Anpassungen und Effekte mit eigenen Dialogen,
Dateiformate für Öffnen und Speichern unter, Werkzeuge, Befehle in den Menüs, der Befehlsleiste
und der Titelleiste, Fenster, Dialoge, Einstellungsseiten und Einträge in der Statusleiste. Plugins
ändern nichts an dem, was Zenolith selbst anzeigt; ihre Fenster und Dialoge bestehen aus den
Bausteinen von Zenolith und passen so zu jedem Design.

**Einstellungen → Plugins** zeigt die Plugins mit ihrem Zustand und dem, was sie hinzufügen, lässt
Sie jedes einzeln ein- oder ausschalten und erklärt, warum ein Plugin nicht geladen werden konnte.
**Plugin installieren…** installiert eine `.zenplugin`-Datei, und **Entfernen** entfernt ein Plugin
wieder. **Aus Repository installieren…** installiert Plugins aus Katalogen: aus dem offiziellen,
dessen Plugins die Entwickler von Zenolith Version für Version prüfen, und aus weiteren, die Sie
hinzufügen. Ein Plugin aus einem Katalog wird nur auf Versionen aktualisiert, die dieser Katalog
freigegeben hat, Plugins ohne öffentlichen Quellcode sind gekennzeichnet, und Versionen, die ein
Katalog zurückzieht, werden nicht mehr geladen. Sie können auch das GitHub-Repository eines
Plugins eingeben, um dessen neueste Version ohne Prüfung zu installieren. Ist die Suche nach
Updates eingeschaltet, weist Zenolith Sie auch auf neue Versionen Ihrer Plugins hin. Stürzt
Zenolith ab, während ein Plugin läuft, wird dieses Plugin beim nächsten Start ausgeschaltet.
Plugins, die Teile der Plugin-API verwenden, die bald entfernt werden, werden markiert, mit dem,
was Sie stattdessen verwenden sollten.

Das SDK in `sdk/` erklärt, wie man ein Plugin schreibt, und enthält ein Beispiel, das zugleich die
Vorlage für ein Plugin-Repository ist; Plugins dürfen jede Lizenz verwenden. Mit `--no-plugins`
starten Sie ohne Plugins.
