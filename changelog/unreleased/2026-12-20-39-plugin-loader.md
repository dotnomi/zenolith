---
type: new
title: Plugins can be loaded
title_de: Plugins können geladen werden
---
Zenolith now loads plugins from `~/.local/share/zenolith/plugins` and from the plugins folder for
all users. **Settings → Plugins** lists them with their state, lets you turn each one on or off and
explains why a plugin could not be loaded. If Zenolith crashes while a plugin is running, that
plugin is turned off at the next start. Plugins that use parts of the plugin API that are about to
be removed are marked, with what to use instead.

This first version of the plugin API is the groundwork: plugins can start, stop and write to the
log. Effects, file formats, tools, commands and panels follow. The SDK in `sdk/` explains how to
write a plugin; plugins may use any license. Start with `--no-plugins` to leave them out.
<!-- de -->
Zenolith lädt jetzt Plugins aus `~/.local/share/zenolith/plugins` und aus dem Plugin-Ordner für alle
Benutzer. **Einstellungen → Plugins** zeigt sie mit ihrem Zustand an, lässt Sie jedes einzeln ein-
oder ausschalten und erklärt, warum ein Plugin nicht geladen werden konnte. Stürzt Zenolith ab,
während ein Plugin läuft, wird dieses Plugin beim nächsten Start ausgeschaltet. Plugins, die Teile
der Plugin-API verwenden, die bald entfernt werden, werden markiert, mit dem, was Sie stattdessen
verwenden sollten.

Diese erste Version der Plugin-API ist das Fundament: Plugins können starten, beenden und ins
Protokoll schreiben. Effekte, Dateiformate, Werkzeuge, Befehle und Fenster folgen. Das SDK in
`sdk/` erklärt, wie man ein Plugin schreibt; Plugins dürfen jede Lizenz verwenden. Mit
`--no-plugins` starten Sie ohne Plugins.
