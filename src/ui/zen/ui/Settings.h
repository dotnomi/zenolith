// SPDX-License-Identifier: GPL-3.0-or-later
// Application settings (DLG-SETTINGS), stored via QSettings.
#pragma once

#include <zen/tools/Tool.h>
#include <zen/ui/Theme.h>
#include <zen/ui/Update.h>

#include <QColor>
#include <QString>

#include <optional>
#include <vector>

class QSettings;

namespace zen::ui {

/// Color scheme (User Interface ▸ Color scheme). "System" follows the light or dark appearance
/// of the desktop. DEVIATION: the original also has a "Blue" scheme; here the accent color is
/// chosen separately (see accentPresets()).
enum class ColorScheme { System, Light, Dark };

/// Preset accent colors (User Interface ▸ Accent color). The id is stored in the settings.
struct AccentPreset {
    QString id;
    QColor color;
};
[[nodiscard]] const std::vector<AccentPreset>& accentPresets();

struct AppSettings {
    // User interface
    bool animations = true;
    bool translucentWindows = true;
    bool overscroll = true;
    bool autoScroll = true;
    bool autoSelectNextLayer = false;
    ColorScheme colorScheme = ColorScheme::System;
    QString accent; ///< id of an accent preset; empty = accent color of the system
    QString language; ///< empty = system language (resolved on load)

    // Canvas
    bool canvasShadow = true;
    bool customCanvasColor = false;
    QColor canvasColor{128, 128, 128};
    double checkerBrightness = 0.75; ///< 0 … 1, brightness of the light checkerboard squares ⚠︎
    bool solidTransparency = false;  ///< show transparent areas in one color instead of the checkerboard
    QColor transparencyColor{0x00, 0xB1, 0x40}; ///< that color (a green screen green by default)

    // Tools
    QString defaultTool = QStringLiteral("paintbrush");
    tools::ToolSettings toolDefaults;

    // Pen & tablet
    bool tabletPressure = true;

    // Color management
    bool colorManagement = true;

    // Updates (zen/ui/Update.h)
    /// Look for updates once a day. nullopt = not asked yet: the program asks once before it
    /// goes online for the first time.
    std::optional<bool> checkForUpdates;
    UpdateChannel updateChannel = buildChannel();

    [[nodiscard]] static AppSettings load();
    void save() const;
};

void writeToolSettings(QSettings& settings, const tools::ToolSettings& value);
[[nodiscard]] tools::ToolSettings readToolSettings(const QSettings& settings);

/// System appearance via the xdg-desktop-portal (LNX-05).
struct SystemAppearance {
    std::optional<ThemeKind> scheme; ///< none = no preference
    std::optional<QColor> accent;
};
[[nodiscard]] SystemAppearance querySystemAppearance();

/// Theme and accent color for the settings. "System" (scheme or accent) follows the desktop;
/// without a system accent color the accent of the design tokens stays.
struct ResolvedTheme {
    ThemeKind kind = ThemeKind::Light;
    std::optional<QColor> accent;
};
[[nodiscard]] ResolvedTheme resolveTheme(ColorScheme scheme, const QString& accent, const SystemAppearance& system);
/// Whether the theme depends on the system appearance (then the portal is asked and watched).
[[nodiscard]] bool followsSystem(const AppSettings& settings);

} // namespace zen::ui
