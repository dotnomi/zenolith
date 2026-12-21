/* SPDX-License-Identifier: MIT */
/* An example plugin: an adjustment ("Warm Tone") and a command that counts the layers.
 * Build it with CMakeLists.txt next to this file; see sdk/README.md. */
#include <zenolith/plugin.h>

#include <stdio.h>
#include <string.h>

static zen_plugin* g_plugin;

ZEN_PLUGIN_EXPORT const zen_plugin_info* zen_plugin_query(void) {
    static const zen_plugin_info info = {
        sizeof(zen_plugin_info), ZEN_PLUGIN_API_MAJOR, ZEN_PLUGIN_API_MINOR,
        "org.example.hello", "Hello", "1.0.0", "Example Author", "MIT",
        "https://example.org/hello", "Shows how a plugin adds an adjustment and a command.",
    };
    return &info;
}

/* --- Warm Tone: more red, less blue -------------------------------------------------------- */

static void describe(void* user, zen_properties* properties) {
    (void)user;
    zen_properties_add_int(properties, "amount", zen_tr(g_plugin, "Amount"), 0, 100, 30);
    zen_properties_set_style(properties, "amount", ZEN_SLIDER_TEMPERATURE);
}

static uint8_t clamp(int value) { return (uint8_t)(value < 0 ? 0 : (value > 255 ? 255 : value)); }

/* Called on several threads at once for different rows: only touch args->rect. */
static void render(void* user, const zen_render_args* args) {
    const int amount = zen_values_int(args->values, "amount");
    int32_t x, y;
    (void)user;
    for (y = args->rect.y; y < args->rect.y + args->rect.height; ++y) {
        const zen_color* in = args->source->pixels + (ptrdiff_t)y * args->source->stride;
        zen_color* out = args->target->pixels + (ptrdiff_t)y * args->target->stride;
        if (zen_render_cancelled(args)) {
            return;
        }
        for (x = args->rect.x; x < args->rect.x + args->rect.width; ++x) {
            out[x] = in[x];
            out[x].r = clamp(in[x].r + amount * 64 / 100);
            out[x].b = clamp(in[x].b - amount * 64 / 100);
        }
    }
}

/* --- Count Layers -------------------------------------------------------------------------- */

static void count_layers(void* user) {
    char text[128];
    zen_document* document = zen_active_document();
    (void)user;
    snprintf(text, sizeof text, zen_tr(g_plugin, "The image has %d layers."), (int)zen_document_layer_count(document));
    zen_show_message(g_plugin, zen_tr(g_plugin, "Hello"), text);
}

ZEN_PLUGIN_EXPORT int zen_plugin_init(zen_plugin* plugin) {
    zen_effect_desc effect;
    zen_command_desc command;
    g_plugin = plugin;

    memset(&effect, 0, sizeof effect);
    effect.size = sizeof effect;
    effect.id = "warm-tone";
    effect.name = zen_tr(plugin, "Warm Tone");
    effect.category = "Adjustments";
    effect.has_dialog = 1;
    effect.describe = describe;
    effect.render = render;
    if (zen_register_effect(plugin, &effect) != 0) {
        return 1;
    }

    memset(&command, 0, sizeof command);
    command.size = sizeof command;
    command.id = "count-layers";
    command.name = zen_tr(plugin, "Count Layers");
    command.icon = "icons/hello.svg";
    command.needs_document = 1;
    command.run = count_layers;
    if (zen_register_command(plugin, &command) != 0 || zen_add_menu_item(plugin, "count-layers", "Layers") != 0 ||
        zen_add_command_bar_button(plugin, "count-layers") != 0) {
        return 2;
    }
    zen_log(plugin, ZEN_LOG_INFO, "Hello is ready.");
    return 0;
}
