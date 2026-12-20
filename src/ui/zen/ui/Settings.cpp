// SPDX-License-Identifier: GPL-3.0-or-later
#include <zen/core/Layer.h>
#include <zen/core/Shapes.h>
#include <zen/ui/Settings.h>

#include <zen/core/Hatch.h>

#include <zen/ui/Language.h>

#include <QDBusArgument>
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusReply>
#include <QDBusVariant>
#include <QSettings>

#include <algorithm>
#include <cmath>

namespace zen::ui {

namespace {

template <typename E>
E readEnum(const QSettings& s, const QString& key, E fallback, int count) {
    const int v = s.value(key, int(fallback)).toInt();
    return (v >= 0 && v < count) ? E(v) : fallback;
}

int readInt(const QSettings& s, const QString& key, int fallback, int lo, int hi) {
    bool ok = false;
    const int v = s.value(key, fallback).toInt(&ok);
    return ok ? std::clamp(v, lo, hi) : fallback;
}

bool readBool(const QSettings& s, const QString& key, bool fallback) { return s.value(key, fallback).toBool(); }

} // namespace

void writeToolSettings(QSettings& s, const tools::ToolSettings& t) {
    s.setValue(QStringLiteral("brushWidth"), t.brushWidth);
    s.setValue(QStringLiteral("hardness"), t.hardness);
    s.setValue(QStringLiteral("brushSpacing"), t.brushSpacing);
    s.setValue(QStringLiteral("antialias"), t.antialias);
    s.setValue(QStringLiteral("blend"), int(t.blend));
    s.setValue(QStringLiteral("blendMode"), int(t.blendMode));
    s.setValue(QStringLiteral("floodMode"), int(t.floodMode));
    s.setValue(QStringLiteral("tolerance"), t.tolerance);
    s.setValue(QStringLiteral("sampling"), int(t.sampling));
    s.setValue(QStringLiteral("pickerSize"), t.pickerSize);
    s.setValue(QStringLiteral("selectionMode"), int(t.selectionMode));
    s.setValue(QStringLiteral("interpolation"), int(t.interpolation));
    s.setValue(QStringLiteral("gradientType"), int(t.gradientType));
    s.setValue(QStringLiteral("gradientRepeat"), int(t.gradientRepeat));
    s.setValue(QStringLiteral("gradientAlpha"), t.gradientAlpha);
    s.setValue(QStringLiteral("curveType"), int(t.curveType));
    s.setValue(QStringLiteral("lineStartCap"), int(t.lineStartCap));
    s.setValue(QStringLiteral("lineEndCap"), int(t.lineEndCap));
    s.setValue(QStringLiteral("lineDash"), int(t.lineDash));
    s.setValue(QStringLiteral("shapeKind"), int(t.shapeKind));
    s.setValue(QStringLiteral("shapeDrawType"), int(t.shapeDrawType));
    s.setValue(QStringLiteral("textFamily"), QString::fromStdString(t.text.family));
    s.setValue(QStringLiteral("textSize"), t.text.pointSize);
    s.setValue(QStringLiteral("textFixed96"), t.text.fixed96);
    s.setValue(QStringLiteral("textBold"), t.text.bold);
    s.setValue(QStringLiteral("textItalic"), t.text.italic);
    s.setValue(QStringLiteral("textUnderline"), t.text.underline);
    s.setValue(QStringLiteral("textStrikeout"), t.text.strikeout);
    s.setValue(QStringLiteral("textAlign"), int(t.text.align));
    s.setValue(QStringLiteral("textRenderMode"), int(t.text.renderMode));
    s.setValue(QStringLiteral("recolorSampleSecondary"), t.recolorSampleSecondary);
    s.setValue(QStringLiteral("tolerancePremultiplied"), t.tolerancePremultiplied);
    s.setValue(QStringLiteral("fillHatch"), t.fillHatch);
    s.setValue(QStringLiteral("pickerAfter"), int(t.pickerAfter));
    s.setValue(QStringLiteral("selectionSize"), int(t.selectionSize));
    s.setValue(QStringLiteral("selectionWidth"), t.selectionWidth);
    s.setValue(QStringLiteral("selectionHeight"), t.selectionHeight);
    s.setValue(QStringLiteral("moveGammaCorrect"), t.moveGammaCorrect);
    s.setValue(QStringLiteral("pressure"), t.pressure);
}

tools::ToolSettings readToolSettings(const QSettings& s) {
    const tools::ToolSettings d;
    tools::ToolSettings t;
    t.brushWidth = readInt(s, QStringLiteral("brushWidth"), d.brushWidth, 1, 2000);
    t.hardness = readInt(s, QStringLiteral("hardness"), d.hardness, 0, 100);
    t.brushSpacing = readInt(s, QStringLiteral("brushSpacing"), d.brushSpacing, 1, 100);
    t.antialias = readBool(s, QStringLiteral("antialias"), d.antialias);
    t.blend = readEnum(s, QStringLiteral("blend"), d.blend, 3);
    t.blendMode = readEnum(s, QStringLiteral("blendMode"), d.blendMode, core::kBlendModeCount);
    t.floodMode = readEnum(s, QStringLiteral("floodMode"), d.floodMode, 2);
    t.tolerance = readInt(s, QStringLiteral("tolerance"), d.tolerance, 0, 100);
    t.sampling = readEnum(s, QStringLiteral("sampling"), d.sampling, 2);
    t.pickerSize = readInt(s, QStringLiteral("pickerSize"), d.pickerSize, 1, 51);
    t.selectionMode = readEnum(s, QStringLiteral("selectionMode"), d.selectionMode, 5);
    t.interpolation = readEnum(s, QStringLiteral("interpolation"), d.interpolation, 3);
    t.gradientType = readEnum(s, QStringLiteral("gradientType"), d.gradientType, 7);
    t.gradientRepeat = readEnum(s, QStringLiteral("gradientRepeat"), d.gradientRepeat, 3);
    t.gradientAlpha = readBool(s, QStringLiteral("gradientAlpha"), d.gradientAlpha);
    t.curveType = readEnum(s, QStringLiteral("curveType"), d.curveType, 3);
    t.lineStartCap = readEnum(s, QStringLiteral("lineStartCap"), d.lineStartCap, 4);
    t.lineEndCap = readEnum(s, QStringLiteral("lineEndCap"), d.lineEndCap, 4);
    t.lineDash = readEnum(s, QStringLiteral("lineDash"), d.lineDash, 5);
    t.shapeKind = readEnum(s, QStringLiteral("shapeKind"), d.shapeKind, core::kShapeKindCount);
    t.shapeDrawType = readEnum(s, QStringLiteral("shapeDrawType"), d.shapeDrawType, 3);
    const QString family = s.value(QStringLiteral("textFamily")).toString();
    t.text.family = family.isEmpty() ? d.text.family : family.toStdString();
    const double size = s.value(QStringLiteral("textSize"), d.text.pointSize).toDouble();
    t.text.pointSize = (std::isfinite(size) && size > 0 && size <= 2000) ? size : d.text.pointSize;
    t.text.fixed96 = readBool(s, QStringLiteral("textFixed96"), d.text.fixed96);
    t.text.bold = readBool(s, QStringLiteral("textBold"), d.text.bold);
    t.text.italic = readBool(s, QStringLiteral("textItalic"), d.text.italic);
    t.text.underline = readBool(s, QStringLiteral("textUnderline"), d.text.underline);
    t.text.strikeout = readBool(s, QStringLiteral("textStrikeout"), d.text.strikeout);
    t.text.align = readEnum(s, QStringLiteral("textAlign"), d.text.align, 3);
    t.text.renderMode = readEnum(s, QStringLiteral("textRenderMode"), d.text.renderMode, 3);
    t.recolorSampleSecondary = readBool(s, QStringLiteral("recolorSampleSecondary"), d.recolorSampleSecondary);
    t.tolerancePremultiplied = readBool(s, QStringLiteral("tolerancePremultiplied"), d.tolerancePremultiplied);
    t.fillHatch = std::clamp(s.value(QStringLiteral("fillHatch"), d.fillHatch).toInt(), 0, core::kHatchCount);
    t.pickerAfter = tools::PickerAfter(std::clamp(s.value(QStringLiteral("pickerAfter"), int(d.pickerAfter)).toInt(), 0, 2));
    t.selectionSize =
        tools::SelectionSize(std::clamp(s.value(QStringLiteral("selectionSize"), int(d.selectionSize)).toInt(), 0, 2));
    t.selectionWidth = readInt(s, QStringLiteral("selectionWidth"), d.selectionWidth, 1, 65535);
    t.selectionHeight = readInt(s, QStringLiteral("selectionHeight"), d.selectionHeight, 1, 65535);
    t.moveGammaCorrect = s.value(QStringLiteral("moveGammaCorrect"), d.moveGammaCorrect).toBool();
    t.pressure = s.value(QStringLiteral("pressure"), d.pressure).toBool();
    return t;
}

AppSettings AppSettings::load() {
    QSettings s;
    const AppSettings d;
    AppSettings a;
    s.beginGroup(QStringLiteral("ui"));
    a.animations = readBool(s, QStringLiteral("animations"), d.animations);
    a.translucentWindows = readBool(s, QStringLiteral("translucentWindows"), d.translucentWindows);
    a.overscroll = readBool(s, QStringLiteral("overscroll"), d.overscroll);
    a.autoScroll = readBool(s, QStringLiteral("autoScroll"), d.autoScroll);
    a.autoSelectNextLayer = readBool(s, QStringLiteral("autoSelectNextLayer"), d.autoSelectNextLayer);
    if (s.contains(QStringLiteral("theme"))) {
        a.colorScheme = readEnum(s, QStringLiteral("theme"), d.colorScheme, 3);
        a.accent = s.value(QStringLiteral("accent"), d.accent).toString();
    } else if (s.contains(QStringLiteral("colorScheme"))) {
        // Older versions: 0 = default, 1 = blue, 2 = light, 3 = dark
        switch (s.value(QStringLiteral("colorScheme")).toInt()) {
        case 1:
            a.colorScheme = ColorScheme::Light;
            a.accent = QStringLiteral("blue");
            break;
        case 2:
            a.colorScheme = ColorScheme::Light;
            break;
        case 3:
            a.colorScheme = ColorScheme::Dark;
            break;
        default:
            break;
        }
    }
    const auto& presets = accentPresets();
    if (std::none_of(presets.begin(), presets.end(), [&](const AccentPreset& p) { return p.id == a.accent; })) {
        a.accent.clear();
    }
    a.language = s.value(QStringLiteral("language"), d.language).toString();
    if (!availableLanguages().contains(a.language)) {
        a.language = systemLanguage(); // like the original: system language as long as nothing is chosen
    }
    s.endGroup();
    s.beginGroup(QStringLiteral("canvas"));
    a.canvasShadow = readBool(s, QStringLiteral("shadow"), d.canvasShadow);
    a.customCanvasColor = readBool(s, QStringLiteral("customColor"), d.customCanvasColor);
    const QColor color(s.value(QStringLiteral("color"), d.canvasColor.name()).toString());
    a.canvasColor = color.isValid() ? color : d.canvasColor;
    const double brightness = s.value(QStringLiteral("checkerBrightness"), d.checkerBrightness).toDouble();
    a.checkerBrightness = std::isfinite(brightness) ? std::clamp(brightness, 0.0, 1.0) : d.checkerBrightness;
    a.solidTransparency = readBool(s, QStringLiteral("solidTransparency"), d.solidTransparency);
    const QColor solid(s.value(QStringLiteral("transparencyColor"), d.transparencyColor.name()).toString());
    a.transparencyColor = solid.isValid() ? solid : d.transparencyColor;
    s.endGroup();
    s.beginGroup(QStringLiteral("tools"));
    a.defaultTool = s.value(QStringLiteral("defaultTool"), d.defaultTool).toString();
    s.beginGroup(QStringLiteral("defaults"));
    a.toolDefaults = readToolSettings(s);
    s.endGroup();
    s.endGroup();
    a.tabletPressure = readBool(s, QStringLiteral("tablet/pressure"), d.tabletPressure);
    a.colorManagement = readBool(s, QStringLiteral("color/manage"), d.colorManagement);
    if (s.contains(QStringLiteral("updates/check"))) {
        a.checkForUpdates = readBool(s, QStringLiteral("updates/check"), false);
    }
    a.updateChannel = channelFromId(s.value(QStringLiteral("updates/channel")).toString()).value_or(d.updateChannel);
    return a;
}

void AppSettings::save() const {
    QSettings s;
    s.beginGroup(QStringLiteral("ui"));
    s.setValue(QStringLiteral("animations"), animations);
    s.setValue(QStringLiteral("translucentWindows"), translucentWindows);
    s.setValue(QStringLiteral("overscroll"), overscroll);
    s.setValue(QStringLiteral("autoScroll"), autoScroll);
    s.setValue(QStringLiteral("autoSelectNextLayer"), autoSelectNextLayer);
    s.setValue(QStringLiteral("theme"), int(colorScheme));
    s.setValue(QStringLiteral("accent"), accent);
    s.remove(QStringLiteral("colorScheme"));
    s.setValue(QStringLiteral("language"), language);
    s.endGroup();
    s.beginGroup(QStringLiteral("canvas"));
    s.setValue(QStringLiteral("shadow"), canvasShadow);
    s.setValue(QStringLiteral("customColor"), customCanvasColor);
    s.setValue(QStringLiteral("color"), canvasColor.name());
    s.setValue(QStringLiteral("checkerBrightness"), checkerBrightness);
    s.setValue(QStringLiteral("solidTransparency"), solidTransparency);
    s.setValue(QStringLiteral("transparencyColor"), transparencyColor.name());
    s.endGroup();
    s.beginGroup(QStringLiteral("tools"));
    s.setValue(QStringLiteral("defaultTool"), defaultTool);
    s.beginGroup(QStringLiteral("defaults"));
    writeToolSettings(s, toolDefaults);
    s.endGroup();
    s.endGroup();
    s.setValue(QStringLiteral("tablet/pressure"), tabletPressure);
    s.setValue(QStringLiteral("color/manage"), colorManagement);
    if (checkForUpdates) {
        s.setValue(QStringLiteral("updates/check"), *checkForUpdates);
    } else {
        s.remove(QStringLiteral("updates/check"));
    }
    // Only a channel other than the one of this build is stored: the default follows the build.
    if (updateChannel != buildChannel()) {
        s.setValue(QStringLiteral("updates/channel"), channelId(updateChannel));
    } else {
        s.remove(QStringLiteral("updates/channel"));
    }
}

// --- Portal ----------------------------------------------------------------------------------

namespace {

/// org.freedesktop.portal.Settings.ReadOne returns v (variant, double-wrapped depending on version).
std::optional<QVariant> readPortal(const QString& key) {
    QDBusMessage msg = QDBusMessage::createMethodCall(
        QStringLiteral("org.freedesktop.portal.Desktop"), QStringLiteral("/org/freedesktop/portal/desktop"),
        QStringLiteral("org.freedesktop.portal.Settings"), QStringLiteral("ReadOne"));
    msg << QStringLiteral("org.freedesktop.appearance") << key;
    const QDBusMessage reply = QDBusConnection::sessionBus().call(msg, QDBus::Block, 300);
    if (reply.type() != QDBusMessage::ReplyMessage || reply.arguments().isEmpty()) {
        return std::nullopt;
    }
    QVariant v = reply.arguments().front();
    while (v.canConvert<QDBusVariant>() && v.userType() == qMetaTypeId<QDBusVariant>()) {
        v = v.value<QDBusVariant>().variant();
    }
    return v;
}

} // namespace

SystemAppearance querySystemAppearance() {
    SystemAppearance a;
    if (!QDBusConnection::sessionBus().isConnected()) {
        return a;
    }
    if (const auto scheme = readPortal(QStringLiteral("color-scheme"))) {
        const uint v = scheme->toUInt();
        if (v == 1) {
            a.scheme = ThemeKind::Dark;
        } else if (v == 2) {
            a.scheme = ThemeKind::Light;
        }
    }
    if (const auto accent = readPortal(QStringLiteral("accent-color"))) {
        if (accent->userType() == qMetaTypeId<QDBusArgument>()) {
            const QDBusArgument arg = accent->value<QDBusArgument>();
            double r = -1, g = -1, b = -1;
            arg.beginStructure();
            arg >> r >> g >> b;
            arg.endStructure();
            if (r >= 0 && r <= 1 && g >= 0 && g <= 1 && b >= 0 && b <= 1) {
                a.accent = QColor::fromRgbF(float(r), float(g), float(b));
            }
        }
    }
    return a;
}

const std::vector<AccentPreset>& accentPresets() {
    // Readable with white text on light and dark backgrounds.
    static const std::vector<AccentPreset> presets = {
        {QStringLiteral("violet"), QColor(0x5B, 0x57, 0xE0)}, {QStringLiteral("blue"), QColor(0x1F, 0x6F, 0xD6)},
        {QStringLiteral("teal"), QColor(0x0E, 0x86, 0x8C)},   {QStringLiteral("green"), QColor(0x2E, 0x8B, 0x4A)},
        {QStringLiteral("yellow"), QColor(0xC2, 0x8A, 0x00)}, {QStringLiteral("orange"), QColor(0xE0, 0x6A, 0x12)},
        {QStringLiteral("red"), QColor(0xD9, 0x34, 0x45)},    {QStringLiteral("pink"), QColor(0xD1, 0x4A, 0x8E)},
        {QStringLiteral("slate"), QColor(0x5F, 0x6E, 0x80)},
    };
    return presets;
}

ResolvedTheme resolveTheme(ColorScheme scheme, const QString& accent, const SystemAppearance& system) {
    ResolvedTheme r;
    switch (scheme) {
    case ColorScheme::Light:
        r.kind = ThemeKind::Light;
        break;
    case ColorScheme::Dark:
        r.kind = ThemeKind::Dark;
        break;
    case ColorScheme::System:
        r.kind = system.scheme.value_or(Theme::detectSystem());
        break;
    }
    if (accent.isEmpty()) {
        r.accent = system.accent;
    } else {
        for (const AccentPreset& p : accentPresets()) {
            if (p.id == accent) {
                r.accent = p.color;
            }
        }
    }
    return r;
}

bool followsSystem(const AppSettings& settings) {
    return settings.colorScheme == ColorScheme::System || settings.accent.isEmpty();
}

} // namespace zen::ui
