// SPDX-License-Identifier: GPL-3.0-or-later
#include <zen/effects/Property.h>

#include <cmath>

namespace zen::effects {

Property Property::integer(std::string id, std::string label, int min, int max, int def) {
    Property p;
    p.id = std::move(id);
    p.label = std::move(label);
    p.kind = PropertyKind::Int;
    p.minimum = min;
    p.maximum = max;
    p.defaultValue = def;
    return p;
}

Property Property::real(std::string id, std::string label, double min, double max, double def, int decimals) {
    Property p = integer(std::move(id), std::move(label), 0, 0, 0);
    p.kind = PropertyKind::Double;
    p.minimum = min;
    p.maximum = max;
    p.defaultValue = def;
    p.decimals = decimals;
    return p;
}

Property Property::angle(std::string id, std::string label, double def) {
    Property p = real(std::move(id), std::move(label), -180, 180, def, 2);
    p.kind = PropertyKind::Angle;
    return p;
}

Property Property::pan(std::string id, std::string label, core::PointF def) {
    Property p = real(std::move(id), std::move(label), -1, 1, 0, 2);
    p.kind = PropertyKind::Pan;
    p.defaultPoint = def;
    return p;
}

Property Property::choice(std::string id, std::string label, std::vector<std::string> choices, int def) {
    Property p = integer(std::move(id), std::move(label), 0, int(choices.size()) - 1, def);
    p.kind = PropertyKind::Choice;
    p.choices = std::move(choices);
    return p;
}

Property Property::flag(std::string id, std::string label, bool def) {
    Property p = integer(std::move(id), std::move(label), 0, 1, def ? 1 : 0);
    p.kind = PropertyKind::Bool;
    return p;
}

Property Property::color(std::string id, std::string label, core::ColorBgra def, bool alpha) {
    Property p = integer(std::move(id), std::move(label), 0, 0, 0);
    p.kind = PropertyKind::Color;
    p.defaultColor = def;
    p.colorAlpha = alpha;
    return p;
}

Property Property::seed(std::string id, std::string text) {
    Property p = integer(std::move(id), {}, 0, 0x7fffffff, 0);
    p.kind = PropertyKind::Seed;
    p.buttonText = std::move(text);
    return p;
}

Property Property::note(std::string text) {
    Property p;
    p.id = "note";
    p.label = std::move(text);
    p.kind = PropertyKind::Note;
    return p;
}

PropertyValues PropertyValues::defaults(const PropertySchema& schema) {
    PropertyValues v;
    for (const Property& p : schema) {
        switch (p.kind) {
        case PropertyKind::Pan:
            v.setPoint(p.id, p.defaultPoint);
            break;
        case PropertyKind::Color:
            v.setColor(p.id, p.defaultColor);
            break;
        case PropertyKind::Note:
            break;
        default:
            v.setNumber(p.id, p.defaultValue);
            break;
        }
    }
    return v;
}

double PropertyValues::number(const std::string& id) const {
    const auto it = m_numbers.find(id);
    return it == m_numbers.end() ? 0.0 : it->second;
}

int PropertyValues::integer(const std::string& id) const { return int(std::lround(number(id))); }

std::uint32_t PropertyValues::seed(const std::string& id) const { return std::uint32_t(std::llround(number(id))); }

core::PointF PropertyValues::point(const std::string& id) const {
    const auto it = m_points.find(id);
    return it == m_points.end() ? core::PointF{0, 0} : it->second;
}

core::ColorBgra PropertyValues::color(const std::string& id) const {
    const auto it = m_colors.find(id);
    return it == m_colors.end() ? core::ColorBgra::black() : it->second;
}

const std::vector<double>& PropertyValues::list(const std::string& id) const {
    static const std::vector<double> kEmpty;
    const auto it = m_lists.find(id);
    return it == m_lists.end() ? kEmpty : it->second;
}

} // namespace zen::effects
