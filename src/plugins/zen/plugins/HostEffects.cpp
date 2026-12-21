// SPDX-License-Identifier: GPL-3.0-or-later
// Properties and effects of plugins (plugin API: "Properties", "Effects").
#include "Host.h"

#include <zen/core/Property.h>
#include <zen/effects/Effect.h>

#include <memory>

namespace zen::plugins::host {

namespace {

using core::Property;
using core::PropertySchema;
using core::PropertyValues;

PropertySchema* schemaOf(zen_properties* p) { return reinterpret_cast<PropertySchema*>(p); }
const PropertyValues* valuesOf(const zen_values* v) { return reinterpret_cast<const PropertyValues*>(v); }

std::string str(const char* text) { return text ? std::string(text) : std::string(); }

void addProperty(zen_properties* props, Property property) {
    if (props && !property.id.empty()) {
        schemaOf(props)->push_back(std::move(property));
    }
}

Property* findProperty(zen_properties* props, const char* id) {
    if (!props || !id) {
        return nullptr;
    }
    for (Property& p : *schemaOf(props)) {
        if (p.id == id) {
            return &p;
        }
    }
    return nullptr;
}

core::ColorBgra toCore(zen_color c) { return {c.b, c.g, c.r, c.a}; }
zen_color toC(core::ColorBgra c) { return {c.b, c.g, c.r, c.a}; }

// --- Properties ---------------------------------------------------------------------------------

void addInt(zen_properties* p, const char* id, const char* label, int32_t min, int32_t max, int32_t value) {
    addProperty(p, Property::integer(str(id), str(label), min, std::max(min, max), std::clamp(value, min, std::max(min, max))));
}
void addDouble(zen_properties* p, const char* id, const char* label, double min, double max, double value, int32_t decimals) {
    addProperty(p, Property::real(str(id), str(label), min, std::max(min, max), std::clamp(value, min, std::max(min, max)),
                                  std::clamp(decimals, 0, 6)));
}
void addAngle(zen_properties* p, const char* id, const char* label, double degrees) {
    addProperty(p, Property::angle(str(id), str(label), degrees));
}
void addPan(zen_properties* p, const char* id, const char* label, double x, double y) {
    addProperty(p, Property::pan(str(id), str(label), {x, y}));
}
void addChoice(zen_properties* p, const char* id, const char* label, const char* const* choices, uint32_t count, int32_t index) {
    std::vector<std::string> list;
    for (uint32_t i = 0; choices && i < count; ++i) {
        list.push_back(str(choices[i]));
    }
    if (list.empty()) {
        return;
    }
    addProperty(p, Property::choice(str(id), str(label), std::move(list), std::clamp<int>(index, 0, int(count) - 1)));
}
void addBool(zen_properties* p, const char* id, const char* label, int32_t value) {
    addProperty(p, Property::flag(str(id), str(label), value != 0));
}
void addColor(zen_properties* p, const char* id, const char* label, zen_color value, int32_t alpha) {
    addProperty(p, Property::color(str(id), str(label), toCore(value), alpha != 0));
}
void addSeed(zen_properties* p, const char* id, const char* button) {
    addProperty(p, Property::seed(str(id), button && *button ? std::string(button) : std::string("Reseed")));
}
void addNote(zen_properties* p, const char* text) {
    if (p && text) {
        Property note = Property::note(text);
        note.id = "note-" + std::to_string(schemaOf(p)->size()); // notes need an ID of their own
        schemaOf(p)->push_back(std::move(note));
    }
}
void setTab(zen_properties* p, const char* id, const char* tab) {
    if (Property* property = findProperty(p, id)) {
        property->tab = str(tab);
    }
}
void setStyle(zen_properties* p, const char* id, zen_slider_style style) {
    if (Property* property = findProperty(p, id); property && style >= ZEN_SLIDER_PLAIN && style <= ZEN_SLIDER_TINT) {
        property->style = static_cast<core::SliderStyle>(style);
    }
}
void enableWhen(zen_properties* p, const char* id, const char* flag) {
    if (Property* property = findProperty(p, id)) {
        property->enabledBy = str(flag);
    }
}

double valueNumber(const zen_values* v, const char* id) { return v && id && valuesOf(v)->has(id) ? valuesOf(v)->number(id) : 0.0; }
int32_t valueInt(const zen_values* v, const char* id) { return v && id && valuesOf(v)->has(id) ? valuesOf(v)->integer(id) : 0; }
zen_color valueColor(const zen_values* v, const char* id) { return v && id ? toC(valuesOf(v)->color(id)) : zen_color{}; }
zen_point valuePoint(const zen_values* v, const char* id) {
    if (!v || !id) {
        return {};
    }
    const core::PointF p = valuesOf(v)->point(id);
    return {p.x, p.y};
}
uint32_t valueSeed(const zen_values* v, const char* id) { return v && id && valuesOf(v)->has(id) ? valuesOf(v)->seed(id) : 0; }

// --- Effects ------------------------------------------------------------------------------------

/// What prepare returned, freed with release when the run ends.
struct Prepared {
    void* data = nullptr;
    zen_effect_release_fn release = nullptr;
    void* user = nullptr;
    ~Prepared() {
        if (data && release) {
            release(user, data);
        }
    }
};

zen_bitmap bitmapOf(const core::ImageBuffer& buffer) {
    return {buffer.width(), buffer.height(), buffer.width(),
            reinterpret_cast<zen_color*>(const_cast<core::ColorBgra*>(buffer.pixels.data()))};
}

zen_effect_env envOf(const effects::EffectEnvironment& env) {
    zen_effect_env e{};
    e.size = sizeof(zen_effect_env);
    e.primary = toC(env.primary);
    e.secondary = toC(env.secondary);
    e.image_width = env.imageSize.width;
    e.image_height = env.imageSize.height;
    e.bounds = {env.bounds.x, env.bounds.y, env.bounds.width, env.bounds.height};
    return e;
}

class PluginEffect final : public effects::Effect {
public:
    PluginEffect(effects::EffectInfo info, PropertySchema schema, const zen_effect_desc& desc)
        : m_info(std::move(info)), m_schema(std::move(schema)), m_desc(desc) {}

    [[nodiscard]] effects::EffectInfo info() const override { return m_info; }
    [[nodiscard]] PropertySchema schema() const override { return m_schema; }

    [[nodiscard]] std::shared_ptr<const void> prepare(const core::ImageBuffer& src, const PropertyValues& values,
                                                      const effects::EffectEnvironment& env) const override {
        auto prepared = std::make_shared<Prepared>();
        if (m_desc.prepare) {
            const zen_bitmap source = bitmapOf(src);
            const zen_effect_env e = envOf(env);
            prepared->data = m_desc.prepare(m_desc.user, &source, reinterpret_cast<const zen_values*>(&values), &e);
            prepared->release = m_desc.release;
            prepared->user = m_desc.user;
        }
        return prepared;
    }

    void render(const effects::RenderContext& ctx) const override {
        const zen_bitmap source = bitmapOf(ctx.src);
        zen_bitmap target = bitmapOf(ctx.dst);
        const zen_effect_env env = envOf(ctx.env);
        zen_render_args args{};
        args.size = sizeof(zen_render_args);
        args.source = &source;
        args.target = &target;
        args.rect = {ctx.rect.x, ctx.rect.y, ctx.rect.width, ctx.rect.height};
        args.values = reinterpret_cast<const zen_values*>(&ctx.values);
        args.env = &env;
        args.prepared = ctx.prepared ? static_cast<const Prepared*>(ctx.prepared)->data : nullptr;
        args.job = reinterpret_cast<zen_render*>(const_cast<effects::RenderContext*>(&ctx));
        m_desc.render(m_desc.user, &args);
    }

private:
    effects::EffectInfo m_info;
    PropertySchema m_schema;
    zen_effect_desc m_desc;
};

int32_t registerEffect(zen_plugin* plugin, const zen_effect_desc* source) {
    if (!canRegister(plugin, "zen_register_effect")) {
        return -1;
    }
    zen_effect_desc desc;
    if (!copyDesc(plugin, source, ZEN_SIZE_UP_TO(zen_effect_desc, user), &desc, "zen_register_effect")) {
        return -1;
    }
    const QString id = fromC(desc.id);
    if (id.isEmpty() || !desc.name || !*desc.name || !desc.render) {
        warn(plugin, QStringLiteral("zen_register_effect: id, name and render are required"));
        return -1;
    }
    const QString fullId = contributionId(QString::fromUtf8(plugin->id), id);
    for (const auto& existing : plugin->pending->effects) {
        if (QString::fromStdString(existing->info().id) == fullId) {
            warn(plugin, QStringLiteral("zen_register_effect: the ID %1 is used twice").arg(id));
            return -1;
        }
    }
    effects::EffectInfo info;
    info.id = fullId.toStdString();
    info.inventoryId = info.id; // the action of the menu entry
    info.name = desc.name;
    info.category = desc.category && *desc.category ? desc.category : "Stylize";
    info.hasDialog = desc.has_dialog != 0;
    info.shortcut = str(desc.shortcut);
    PropertySchema schema;
    if (desc.describe) {
        desc.describe(desc.user, reinterpret_cast<zen_properties*>(&schema));
    }
    plugin->pending->effects.push_back(std::make_unique<PluginEffect>(std::move(info), std::move(schema), desc));
    return 0;
}

int32_t renderCancelled(const zen_render_args* args) {
    return args && args->job && reinterpret_cast<const effects::RenderContext*>(args->job)->cancelled() ? 1 : 0;
}

} // namespace

void fillEffects(zen_host_table& t) {
    t.zen_properties_add_int = addInt;
    t.zen_properties_add_double = addDouble;
    t.zen_properties_add_angle = addAngle;
    t.zen_properties_add_pan = addPan;
    t.zen_properties_add_choice = addChoice;
    t.zen_properties_add_bool = addBool;
    t.zen_properties_add_color = addColor;
    t.zen_properties_add_seed = addSeed;
    t.zen_properties_add_note = addNote;
    t.zen_properties_set_tab = setTab;
    t.zen_properties_set_style = setStyle;
    t.zen_properties_enable_when = enableWhen;
    t.zen_values_number = valueNumber;
    t.zen_values_int = valueInt;
    t.zen_values_color = valueColor;
    t.zen_values_point = valuePoint;
    t.zen_values_seed = valueSeed;
    t.zen_register_effect = registerEffect;
    t.zen_render_cancelled = renderCancelled;
}

} // namespace zen::plugins::host
