// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <zen/render/CanvasView.h>
#include <zen/ui/Tokens.h>

#include <QColor>
#include <QFont>
#include <QString>

#include <optional>

namespace zen::ui {

enum class ThemeKind { Light, Dark };

/// Access to the design tokens of the active theme.
/// No widget uses its own color or size values, only these tokens.
class Theme {
public:
    using ColorToken = std::uint32_t tokens::ThemeColors::*;

    /// Applies the theme (also at runtime). `accent` replaces the accent color of the tokens
    /// (chosen accent color or the system accent color via the portal, LNX-05).
    static void apply(ThemeKind kind, std::optional<QColor> accent = std::nullopt);
    /// Active accent color, if it replaces the tokens.
    [[nodiscard]] static std::optional<QColor> accentOverride();
    /// Colors derived with the accent (hover, foreground, selection background).
    [[nodiscard]] static tokens::ThemeColors withAccent(const tokens::ThemeColors& base, ThemeKind kind,
                                                        const QColor& accent);
    [[nodiscard]] static ThemeKind kind();
    [[nodiscard]] static ThemeKind detectSystem();
    [[nodiscard]] static const tokens::ThemeColors& colors();

    [[nodiscard]] static QColor color(ColorToken token);
    [[nodiscard]] static QColor fromArgb(std::uint32_t argb);
    [[nodiscard]] static double panelOpacity() { return colors().panelOpacity; }

    /// Font in pixel size and weight (400/500/600).
    [[nodiscard]] static QFont font(int pixelSize, int weight = tokens::font::weightRegular);
    [[nodiscard]] static QFont captionFont();

    [[nodiscard]] static render::CanvasColors canvasColors();

    /// Is the system title bar in use (SSD fallback)?
    [[nodiscard]] static bool systemTitleBar();
    static void setSystemTitleBar(bool enabled);

private:
    [[nodiscard]] static QString styleSheet(const tokens::ThemeColors& c);
};

} // namespace zen::ui
