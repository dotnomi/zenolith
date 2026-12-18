// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// Property system: effects and save formats describe their parameters,
// the UI builds the dialog from them (slider with number field and "Reset", angle wheel,
// center point field, drop-down list, check box, color, "Reseed", note text).

#include <zen/core/ColorBgra.h>
#include <zen/core/Geometry.h>

#include <cstdint>
#include <initializer_list>
#include <map>
#include <string>
#include <vector>

namespace zen::core {

enum class PropertyKind : std::uint8_t {
    Int,    ///< slider with integers
    Double, ///< slider with decimals
    Angle,  ///< angle wheel (degrees)
    Pan,    ///< center/offset: two values −1 … 1 (or range), field with a preview image
    Choice, ///< drop-down list
    Bool,   ///< check box
    Color,  ///< color with color wheel
    Seed,   ///< "Reseed" button (random seed)
    Note,   ///< note text
};

/// Background of the slider (e.g. rainbow for hue).
enum class SliderStyle : std::uint8_t { Plain, Hue, Saturation, Lightness, Temperature, Tint };

struct Property {
    std::string id;
    std::string label; ///< empty = no label
    PropertyKind kind = PropertyKind::Int;
    double minimum = 0;
    double maximum = 100;
    double defaultValue = 0;
    int decimals = 0;
    bool logarithmic = false;
    std::vector<std::string> choices; ///< Choice
    ColorBgra defaultColor;     ///< Color
    bool colorAlpha = false;          ///< Color with alpha slider
    PointF defaultPoint{0, 0};  ///< Pan
    std::string tab;                  ///< tab (empty = no tab)
    std::string enabledBy;            ///< ID of a check box or choice that enables this value
    std::vector<int> enabledValues;   ///< for a choice: entries the value applies to (empty = check box)
    SliderStyle style = SliderStyle::Plain;
    std::string buttonText;           ///< Seed: button label

    // Building blocks
    static Property integer(std::string id, std::string label, int min, int max, int def);
    static Property real(std::string id, std::string label, double min, double max, double def, int decimals = 2);
    static Property angle(std::string id, std::string label, double def);
    static Property pan(std::string id, std::string label, PointF def = {0, 0});
    static Property choice(std::string id, std::string label, std::vector<std::string> choices, int def = 0);
    static Property flag(std::string id, std::string label, bool def);
    static Property color(std::string id, std::string label, ColorBgra def, bool alpha = false);
    static Property seed(std::string id, std::string text = "Reseed");
    static Property note(std::string text);

    Property& inTab(std::string t) & { tab = std::move(t); return *this; }
    Property&& inTab(std::string t) && { tab = std::move(t); return std::move(*this); }
    Property&& styled(SliderStyle s) && { style = s; return std::move(*this); }
    Property&& enabledWhen(std::string flagId) && { enabledBy = std::move(flagId); return std::move(*this); }
    Property&& enabledFor(std::string choiceId, std::vector<int> values) && {
        enabledBy = std::move(choiceId);
        enabledValues = std::move(values);
        return std::move(*this);
    }
    Property&& log() && { logarithmic = true; return std::move(*this); }
};

using PropertySchema = std::vector<Property>;

/// Values for a schema. Numbers, check boxes, choices and seeds as double.
class PropertyValues {
public:
    PropertyValues() = default;
    /// Short form for numeric values, e.g. {{"quality", 80}}.
    PropertyValues(std::initializer_list<std::pair<const std::string, double>> numbers) : m_numbers(numbers) {}
    [[nodiscard]] static PropertyValues defaults(const PropertySchema& schema);
    /// Default values of the schema, overridden by the values set in `values`.
    [[nodiscard]] static PropertyValues merged(const PropertySchema& schema, const PropertyValues& values);
    /// Is a value currently in effect according to enabledBy/enabledValues?
    [[nodiscard]] bool isEnabled(const Property& p) const;
    [[nodiscard]] bool has(const std::string& id) const { return m_numbers.contains(id); }

    [[nodiscard]] double number(const std::string& id) const;
    [[nodiscard]] int integer(const std::string& id) const;
    [[nodiscard]] bool flag(const std::string& id) const { return number(id) != 0.0; }
    [[nodiscard]] int choice(const std::string& id) const { return integer(id); }
    [[nodiscard]] std::uint32_t seed(const std::string& id) const;
    [[nodiscard]] PointF point(const std::string& id) const;
    [[nodiscard]] ColorBgra color(const std::string& id) const;
    [[nodiscard]] const std::vector<double>& list(const std::string& id) const;

    void setNumber(const std::string& id, double v) { m_numbers[id] = v; }
    void setPoint(const std::string& id, PointF p) { m_points[id] = p; }
    void setColor(const std::string& id, ColorBgra c) { m_colors[id] = c; }
    /// Free number lists for custom dialogs (curve points, levels).
    void setList(const std::string& id, std::vector<double> v) { m_lists[id] = std::move(v); }

    friend bool operator==(const PropertyValues&, const PropertyValues&) = default;

private:
    std::map<std::string, double> m_numbers;
    std::map<std::string, PointF> m_points;
    std::map<std::string, ColorBgra> m_colors;
    std::map<std::string, std::vector<double>> m_lists;
};

} // namespace zen::core
