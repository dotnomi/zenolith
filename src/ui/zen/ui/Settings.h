// SPDX-License-Identifier: GPL-3.0-or-later
// Application settings (DLG-SETTINGS), stored via QSettings.
#pragma once

#include <zen/tools/Tool.h>
#include <zen/ui/Theme.h>

#include <QColor>
#include <QString>

#include <optional>

class QSettings;

namespace zen::ui {

/// Color scheme as in the original (User Interface ▸ Color scheme).
enum class ColorScheme { Standard, Blue, Light, Dark };

struct AppSettings {
    // User interface
    bool animations = true;
    bool translucentWindows = true;
    bool overscroll = true;
    bool autoScroll = true;
    bool autoSelectNextLayer = false;
    ColorScheme colorScheme = ColorScheme::Standard;
    QString language; ///< empty = system language (resolved on load)

    // Canvas
    bool canvasShadow = true;
    bool customCanvasColor = false;
    QColor canvasColor{128, 128, 128};
    double checkerBrightness = 0.75; ///< 0 … 1, brightness of the light checkerboard squares ⚠︎

    // Tools
    QString defaultTool = QStringLiteral("paintbrush");
    tools::ToolSettings toolDefaults;

    // Pen & tablet
    bool tabletPressure = true;

    // Color management
    bool colorManagement = true;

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

/// Theme and accent for a color scheme. "Default" follows the system.

struct ResolvedTheme {
    ThemeKind kind = ThemeKind::Light;
    std::optional<QColor> accent;
};
[[nodiscard]] ResolvedTheme resolveTheme(ColorScheme scheme, const SystemAppearance& system);

} // namespace zen::ui
