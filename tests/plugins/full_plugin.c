/* SPDX-License-Identifier: GPL-3.0-or-later */
/* A plugin that uses every part of the plugin API, for tst_plugins and tst_ui. The tests read
 * what it saw through full_plugin_state(), which is not part of the API. */
#include <zenolith/plugin.h>

#include <stdio.h>
#include <string.h>

#include "full_plugin.h"

static full_plugin_state g_state;
static zen_plugin* g_plugin;

full_plugin_state* full_plugin_state_get(void) { return &g_state; }

const zen_plugin_info* zen_plugin_query(void) {
    static const zen_plugin_info info = {
        sizeof(zen_plugin_info), ZEN_PLUGIN_API_MAJOR, ZEN_PLUGIN_API_MINOR,
        "org.zenolith.test.full", "Full Test Plugin", "2.0.0", "Zenolith contributors",
        "GPL-3.0-or-later", "https://example.org/full", "Uses every part of the plugin API.",
    };
    return &info;
}

/* --- P2: effects ------------------------------------------------------------------------------ */

static void describe_invert(void* user, zen_properties* p) {
    static const char* const channels[] = {"All", "Red only"};
    (void)user;
    zen_properties_add_int(p, "amount", "Amount", 0, 100, 100);
    zen_properties_add_choice(p, "channels", "Channels", channels, 2, 0);
    zen_properties_add_bool(p, "keep-alpha", "Keep transparency", 1);
    zen_properties_add_double(p, "gamma", "Gamma", 0.1, 4.0, 1.0, 2);
    zen_properties_set_style(p, "gamma", ZEN_SLIDER_LIGHTNESS);
    zen_properties_add_angle(p, "angle", "Angle", 45);
    zen_properties_set_tab(p, "angle", "More");
    zen_properties_add_pan(p, "center", "Center", 0.25, -0.5);
    zen_properties_set_tab(p, "center", "More");
    zen_properties_add_color(p, "tint", "Tint", (zen_color){10, 20, 30, 255}, 1);
    zen_properties_add_seed(p, "seed", "Reseed");
    zen_properties_add_note(p, "Inverts the colors.");
    zen_properties_enable_when(p, "gamma", "keep-alpha");
}

/* Inverts red, green and blue; with "Red only" only red. */
static void render_invert(void* user, const zen_render_args* args) {
    const int amount = zen_values_int(args->values, "amount");
    const int red_only = zen_values_int(args->values, "channels") == 1;
    (void)user;
    for (int32_t y = args->rect.y; y < args->rect.y + args->rect.height; ++y) {
        const zen_color* in = args->source->pixels + (ptrdiff_t)y * args->source->stride;
        zen_color* out = args->target->pixels + (ptrdiff_t)y * args->target->stride;
        if (zen_render_cancelled(args)) {
            return;
        }
        for (int32_t x = args->rect.x; x < args->rect.x + args->rect.width; ++x) {
            zen_color c = in[x];
            if (amount > 0) {
                c.r = (uint8_t)(255 - c.r);
                if (!red_only) {
                    c.g = (uint8_t)(255 - c.g);
                    c.b = (uint8_t)(255 - c.b);
                }
            }
            out[x] = c;
        }
    }
}

/* Fills with the primary color; prepare computes the color once. */
static void* prepare_fill(void* user, const zen_bitmap* source, const zen_values* values, const zen_effect_env* env) {
    static zen_color color;
    (void)user;
    (void)source;
    (void)values;
    color = env->primary;
    ++g_state.prepared;
    g_state.env_width = env->image_width;
    return &color;
}

static void release_fill(void* user, void* prepared) {
    (void)user;
    if (prepared) {
        ++g_state.released;
    }
}

static void render_fill(void* user, const zen_render_args* args) {
    const zen_color color = *(const zen_color*)args->prepared;
    (void)user;
    for (int32_t y = args->rect.y; y < args->rect.y + args->rect.height; ++y) {
        zen_color* out = args->target->pixels + (ptrdiff_t)y * args->target->stride;
        for (int32_t x = args->rect.x; x < args->rect.x + args->rect.width; ++x) {
            out[x] = color;
        }
    }
}

static int register_effects(zen_plugin* plugin) {
    zen_effect_desc invert;
    zen_effect_desc fill;
    memset(&invert, 0, sizeof invert);
    invert.size = sizeof invert;
    invert.id = "invert";
    invert.name = "Test Invert";
    invert.category = "Adjustments";
    invert.has_dialog = 1;
    invert.describe = describe_invert;
    invert.render = render_invert;
    if (zen_register_effect(plugin, &invert) != 0) {
        return 1;
    }
    memset(&fill, 0, sizeof fill);
    fill.size = sizeof fill;
    fill.id = "fill";
    fill.name = "Test Fill";
    fill.category = "Plugin Tests";
    fill.shortcut = "Ctrl+Alt+Shift+F9";
    fill.prepare = prepare_fill;
    fill.release = release_fill;
    fill.render = render_fill;
    if (zen_register_effect(plugin, &fill) != 0) {
        return 2;
    }
    /* Wrong uses are refused, not crashes. */
    if (zen_register_effect(plugin, &fill) == 0 || zen_register_effect(plugin, NULL) == 0) {
        return 3;
    }
    return 0;
}

/* --- P3: file formats ------------------------------------------------------------------------- */
/* "ZTST": magic, width, height, layer count, then per layer: name (length + bytes), visible,
 * opacity, blend mode and the pixels. Numbers are 32-bit little endian. */

#include <stdlib.h>

static int put32(zen_output* out, uint32_t v) {
    const uint8_t b[4] = {(uint8_t)v, (uint8_t)(v >> 8), (uint8_t)(v >> 16), (uint8_t)(v >> 24)};
    return zen_output_write(out, b, 4);
}

static uint32_t get32(const uint8_t* p) {
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static int32_t matches_ztst(void* user, const uint8_t* head, size_t size) {
    (void)user;
    return size >= 4 && memcmp(head, "ZTST", 4) == 0;
}

static zen_document* load_ztst(void* user, const uint8_t* data, size_t size, zen_error* error) {
    size_t at = 16;
    uint32_t w, h, n, i;
    zen_document* doc;
    (void)user;
    if (size < 16 || memcmp(data, "ZTST", 4) != 0) {
        zen_error_set(error, "This is not a ZTST file.");
        return NULL;
    }
    w = get32(data + 4);
    h = get32(data + 8);
    n = get32(data + 12);
    doc = zen_document_create((int32_t)w, (int32_t)h);
    if (!doc) {
        zen_error_set(error, "The ZTST image is too large.");
        return NULL;
    }
    for (i = 0; i < n; ++i) {
        uint32_t len;
        char name[256];
        zen_bitmap bitmap;
        int32_t layer;
        if (at + 4 > size || (len = get32(data + at)) > 255 || at + 4 + len + 3 + (size_t)w * h * 4 > size) {
            zen_document_destroy(doc);
            zen_error_set(error, "The ZTST file is damaged.");
            return NULL;
        }
        memcpy(name, data + at + 4, len);
        name[len] = 0;
        at += 4 + len;
        layer = zen_document_add_layer(doc, name, -1);
        zen_layer_set_visible(doc, layer, data[at]);
        zen_layer_set_opacity(doc, layer, data[at + 1]);
        zen_layer_set_blend_mode(doc, layer, (zen_blend_mode)data[at + 2]);
        at += 3;
        bitmap.width = (int32_t)w;
        bitmap.height = (int32_t)h;
        bitmap.stride = (int32_t)w;
        bitmap.pixels = (zen_color*)(void*)(data + at); /* only read */
        zen_layer_write(doc, layer, 0, 0, &bitmap);
        at += (size_t)w * h * 4;
    }
    zen_document_set_dpi(doc, 150, 150);
    ++g_state.loaded;
    return doc;
}

static int32_t save_ztst(void* user, const zen_document* doc, const zen_values* options, zen_output* out, zen_error* error) {
    const int32_t w = zen_document_width(doc), h = zen_document_height(doc);
    const int32_t n = zen_document_layer_count(doc);
    zen_bitmap bitmap;
    int32_t i;
    (void)user;
    g_state.saved_option = zen_values_int(options, "marker");
    if (zen_values_int(options, "fail")) {
        zen_error_set(error, "Saving failed on purpose.");
        return 1;
    }
    bitmap.width = w;
    bitmap.height = h;
    bitmap.stride = w;
    bitmap.pixels = malloc((size_t)w * h * sizeof(zen_color));
    if (!bitmap.pixels) {
        return 1;
    }
    zen_output_write(out, "ZTST", 4);
    put32(out, (uint32_t)w);
    put32(out, (uint32_t)h);
    put32(out, (uint32_t)n);
    for (i = 0; i < n; ++i) {
        const char* name = zen_layer_name(doc, i);
        const uint8_t props[3] = {(uint8_t)zen_layer_visible(doc, i), zen_layer_opacity(doc, i),
                                  (uint8_t)zen_layer_blend_mode(doc, i)};
        put32(out, (uint32_t)strlen(name));
        zen_output_write(out, name, strlen(name));
        zen_output_write(out, props, 3);
        zen_layer_read(doc, i, 0, 0, &bitmap);
        zen_output_write(out, bitmap.pixels, (size_t)w * h * 4);
    }
    /* The flattened image must work too. */
    if (zen_document_render(doc, &bitmap) != 0) {
        free(bitmap.pixels);
        return 2;
    }
    g_state.saved_corner = bitmap.pixels[0];
    free(bitmap.pixels);
    ++g_state.saved;
    return 0;
}

static void describe_ztst(void* user, zen_properties* p) {
    (void)user;
    zen_properties_add_int(p, "marker", "Marker", 0, 9, 7);
    zen_properties_add_bool(p, "fail", "Fail", 0);
}

static int register_formats(zen_plugin* plugin) {
    static const char* const extensions[] = {"ZTST", "ztst2", NULL};
    static const char* const mime[] = {"image/x-zenolith-test", NULL};
    zen_file_type_desc ztst;
    zen_file_type_desc broken;
    memset(&ztst, 0, sizeof ztst);
    ztst.size = sizeof ztst;
    ztst.id = "ztst";
    ztst.name = "Zenolith Test";
    ztst.extensions = extensions;
    ztst.mime_types = mime;
    ztst.supports_layers = 1;
    ztst.matches = matches_ztst;
    ztst.load = load_ztst;
    ztst.save = save_ztst;
    ztst.describe_options = describe_ztst;
    if (zen_register_file_type(plugin, &ztst) != 0) {
        return 1;
    }
    broken = ztst;
    broken.id = "broken";
    broken.extensions = NULL; /* refused */
    if (zen_register_file_type(plugin, &broken) == 0) {
        return 2;
    }
    return 0;
}

/* --- P4: document, commands, menus, bars, events, status bar, settings --------------------------- */

static zen_status_item* g_status;

/* Paints a red 2×2 square at the top left of the active layer and adds a layer: one history step. */
static void run_stamp(void* user) {
    static zen_color red[4] = {{0, 0, 255, 255}, {0, 0, 255, 255}, {0, 0, 255, 255}, {0, 0, 255, 255}};
    zen_bitmap square = {2, 2, 2, red};
    zen_document* doc = zen_active_document();
    (void)user;
    if (!doc) {
        return;
    }
    /* Outside an edit documents of Zenolith cannot change. */
    g_state.write_outside_edit = zen_layer_write(doc, 0, 0, 0, &square);
    if (zen_document_begin_edit(doc, "Stamp") != 0) {
        return;
    }
    g_state.begin_twice = zen_document_begin_edit(doc, "Again");
    zen_layer_write(doc, zen_document_active_layer(doc), 0, 0, &square);
    zen_document_add_layer(doc, "Stamped", -1);
    zen_document_select_rect(doc, (zen_rect){0, 0, 2, 2});
    zen_document_end_edit(doc, 1);
    ++g_state.stamped;
}

/* Adds a layer and takes it back: nothing must remain. */
static void run_discard(void* user) {
    zen_document* doc = zen_active_document();
    (void)user;
    if (doc && zen_document_begin_edit(doc, "Discarded") == 0) {
        zen_document_add_layer(doc, "Gone", -1);
        zen_document_end_edit(doc, 0);
    }
}

static void run_generate(void* user) {
    zen_document* doc = zen_document_create(8, 6);
    zen_color pixels[48];
    zen_bitmap bitmap = {8, 6, 8, pixels};
    int i;
    (void)user;
    for (i = 0; i < 48; ++i) {
        pixels[i] = (zen_color){0, 255, 0, 255};
    }
    zen_layer_write(doc, zen_document_add_layer(doc, "Green", -1), 0, 0, &bitmap);
    g_state.open_result = zen_open_document(doc, "Generated");
}

static void run_colors(void* user) {
    (void)user;
    g_state.secondary = zen_secondary_color();
    zen_set_primary_color((zen_color){1, 2, 3, 255});
    g_state.primary = zen_primary_color();
}

static void run_hello(void* user) {
    (void)user;
    zen_show_message(g_plugin, "Hello", zen_tr(g_plugin, "Hello from the plugin"));
    ++g_state.hello;
}

static void run_toggle(void* user) {
    (void)user;
    ++g_state.toggled;
}

static int32_t toggle_enabled(void* user) {
    (void)user;
    return g_state.toggle_enabled;
}

static void on_event(void* user, const zen_event* event) {
    (void)user;
    if (event->type > 0 && event->type < 9) {
        ++g_state.events[event->type];
    }
    if (event->text) {
        strncpy(g_state.event_text, event->text, sizeof g_state.event_text - 1);
    }
    if (event->type == ZEN_EVENT_DOCUMENT_ACTIVATED || event->type == ZEN_EVENT_DOCUMENT_CHANGED) {
        char text[64];
        if (event->document) {
            snprintf(text, sizeof text, "%d layers", (int)zen_document_layer_count(event->document));
        } else {
            text[0] = 0;
        }
        zen_status_item_set_text(g_status, text, "Layers of the image");
    }
}

static int command(zen_plugin* plugin, const char* id, const char* name, const char* icon, int needs_document,
                   zen_command_fn run, zen_enabled_fn enabled) {
    zen_command_desc desc;
    memset(&desc, 0, sizeof desc);
    desc.size = sizeof desc;
    desc.id = id;
    desc.name = name;
    desc.icon = icon;
    desc.needs_document = needs_document;
    desc.run = run;
    desc.enabled = enabled;
    return zen_register_command(plugin, &desc);
}

static int register_commands(zen_plugin* plugin) {
    int type;
    const char* text = zen_setting_string(plugin, "greeting", "none");
    g_state.runs = (int)zen_setting_number(plugin, "runs", 0) + 1;
    zen_set_setting_number(plugin, "runs", g_state.runs);
    strncpy(g_state.greeting, text, sizeof g_state.greeting - 1);
    zen_set_setting_string(plugin, "greeting", "hello");
    strncpy(g_state.language, zen_language(), sizeof g_state.language - 1);
    strncpy(g_state.translated, zen_tr(plugin, "Hello from the plugin"), sizeof g_state.translated - 1);

    if (command(plugin, "stamp", "Test Stamp", "plugin", 1, run_stamp, NULL) ||
        command(plugin, "discard", "Test Discard", NULL, 1, run_discard, NULL) ||
        command(plugin, "generate", "Test Generate", "icons/generate.svg", 0, run_generate, NULL) ||
        command(plugin, "colors", "Test Colors", NULL, 0, run_colors, NULL) ||
        command(plugin, "hello", "Test Hello", NULL, 0, run_hello, NULL) ||
        command(plugin, "toggle", "Test Toggle", NULL, 0, run_toggle, toggle_enabled)) {
        return 1;
    }
    if (zen_add_menu_item(plugin, "stamp", "Image") || zen_add_menu_item(plugin, "discard", "Layers") ||
        zen_add_menu_item(plugin, "generate", "File") || zen_add_menu_item(plugin, "generate", "Plugin Tests/More") ||
        zen_add_menu_item(plugin, "colors", "Plugin Tests") || zen_add_menu_item(plugin, "hello", "Plugin Tests") ||
        zen_add_menu_item(plugin, "toggle", "Effects/Plugin Tests") || zen_add_command_bar_button(plugin, "stamp") ||
        zen_add_title_bar_button(plugin, "generate")) {
        return 2;
    }
    /* Refused: unknown command, button without icon */
    if (zen_add_menu_item(plugin, "missing", "File") == 0 || zen_add_command_bar_button(plugin, "colors") == 0) {
        return 3;
    }
    for (type = ZEN_EVENT_DOCUMENT_OPENED; type <= ZEN_EVENT_COLORS_CHANGED; ++type) {
        if (zen_subscribe(plugin, (zen_event_type)type, on_event, NULL) != 0) {
            return 4;
        }
    }
    g_status = zen_add_status_item(plugin, "layers");
    if (!g_status || zen_add_status_item(plugin, "layers")) {
        return 5;
    }
    return 0;
}

/* --- P5: tools -------------------------------------------------------------------------------- */
/* "Dots" paints squares of the brush width in the primary color while the button is held. */

static int g_drawing;

static void dot(zen_tool_context* ctx, const zen_pointer_event* e) {
    zen_color pixels[64 * 64];
    const int width = (int)zen_tool_setting(ctx, ZEN_TOOL_OPTION_BRUSH_WIDTH);
    const int size = width < 1 ? 1 : (width > 64 ? 64 : width);
    const zen_color color = zen_primary_color();
    zen_bitmap square;
    int i;
    for (i = 0; i < size * size; ++i) {
        pixels[i] = color;
    }
    square.width = size;
    square.height = size;
    square.stride = size;
    square.pixels = pixels;
    zen_layer_write(zen_tool_document(ctx), zen_document_active_layer(zen_tool_document(ctx)), (int32_t)e->x - size / 2,
                    (int32_t)e->y - size / 2, &square);
}

static void tool_activate(void* user, zen_tool_context* ctx) {
    (void)user;
    ++g_state.tool_activated;
    zen_tool_set_cursor(ctx, ZEN_CURSOR_CROSSHAIR);
    g_state.tool_width = (int)zen_tool_setting(ctx, ZEN_TOOL_OPTION_BRUSH_WIDTH);
}

static void tool_deactivate(void* user, zen_tool_context* ctx) {
    (void)user;
    (void)ctx;
    ++g_state.tool_deactivated;
}

static void tool_down(void* user, zen_tool_context* ctx, const zen_pointer_event* e) {
    zen_document* doc = zen_tool_document(ctx);
    (void)user;
    ++g_state.tool_down;
    g_state.tool_button = e->button;
    g_state.tool_modifiers = (int)e->modifiers;
    g_state.tool_scale = zen_tool_scale(ctx);
    if (doc && zen_document_begin_edit(doc, "Dots") == 0) {
        g_drawing = 1;
        dot(ctx, e);
    }
}

static void tool_move(void* user, zen_tool_context* ctx, const zen_pointer_event* e) {
    zen_point points[2];
    (void)user;
    ++g_state.tool_move;
    g_state.tool_x = e->x;
    g_state.tool_y = e->y;
    if (g_drawing) {
        dot(ctx, e);
    }
    points[0].x = e->x - 5;
    points[0].y = e->y;
    points[1].x = e->x + 5;
    points[1].y = e->y;
    zen_tool_set_overlay_points(ctx, points, 2, 1);
    zen_tool_set_overlay_rect(ctx, e->x - 3, e->y - 3, 6, 6);
}

static void tool_up(void* user, zen_tool_context* ctx, const zen_pointer_event* e) {
    (void)user;
    (void)e;
    ++g_state.tool_up;
    zen_tool_set_overlay_points(ctx, NULL, 0, 0);
    zen_tool_set_overlay_rect(ctx, 0, 0, 0, 0);
    if (g_drawing) {
        g_drawing = 0;
        zen_document_end_edit(zen_tool_document(ctx), 1);
    }
}

static void tool_commit(void* user, zen_tool_context* ctx) {
    (void)user;
    (void)ctx;
    ++g_state.tool_commit;
}

static void tool_cancel(void* user, zen_tool_context* ctx) {
    (void)user;
    ++g_state.tool_cancel;
    if (g_drawing) {
        g_drawing = 0;
        zen_document_end_edit(zen_tool_document(ctx), 0);
    }
}

static int32_t tool_key(void* user, zen_tool_context* ctx, const zen_key_event* e) {
    (void)user;
    (void)ctx;
    if (e->key == ZEN_KEY_NONE && e->text[0]) {
        strncpy(g_state.tool_text, e->text, sizeof g_state.tool_text - 1);
        return 1;
    }
    return 0;
}

static int register_tools(zen_plugin* plugin) {
    static const zen_tool_option options[] = {ZEN_TOOL_OPTION_BRUSH_WIDTH, ZEN_TOOL_OPTION_ANTIALIAS};
    zen_tool_desc tool;
    memset(&tool, 0, sizeof tool);
    tool.size = sizeof tool;
    tool.id = "dots";
    tool.name = "Test Dots";
    tool.icon = "icons/generate.svg";
    tool.shortcut_key = 'j';
    tool.status_hint = "Click and drag to paint dots.";
    tool.options = options;
    tool.option_count = 2;
    tool.activate = tool_activate;
    tool.deactivate = tool_deactivate;
    tool.pointer_down = tool_down;
    tool.pointer_move = tool_move;
    tool.pointer_up = tool_up;
    tool.commit = tool_commit;
    tool.cancel = tool_cancel;
    tool.key = tool_key;
    if (zen_register_tool(plugin, &tool) != 0) {
        return 1;
    }
    tool.icon = NULL; /* refused */
    tool.id = "no-icon";
    return zen_register_tool(plugin, &tool) == 0 ? 2 : 0;
}

/* --- P6: panels, dialogs, building blocks, canvas, settings pages ------------------------------- */

static zen_widget* g_label;
static zen_widget* g_slider;
static zen_widget* g_progress;

static void named(zen_widget* w, const char* name) { zen_widget_set_name(w, name); }

static void on_change(void* user, zen_widget* w) {
    const char* what = (const char*)user;
    ++g_state.changes;
    strncpy(g_state.last_change, what, sizeof g_state.last_change - 1);
    if (strcmp(what, "slider") == 0 || strcmp(what, "toggle") == 0 || strcmp(what, "number") == 0 ||
        strcmp(what, "choice") == 0 || strcmp(what, "angle") == 0 || strcmp(what, "list") == 0 ||
        strcmp(what, "tree") == 0) {
        g_state.last_value = zen_widget_value(w);
    } else if (strcmp(what, "text") == 0) {
        strncpy(g_state.last_text, zen_widget_text(w), sizeof g_state.last_text - 1);
    } else if (strcmp(what, "color") == 0) {
        g_state.last_color = zen_widget_color(w);
    } else if (strcmp(what, "pan") == 0) {
        g_state.last_point = zen_widget_point(w);
    }
}

static void on_refresh(void* user, zen_widget* w) {
    char text[64];
    zen_document* doc = zen_active_document();
    (void)user;
    (void)w;
    snprintf(text, sizeof text, "%d layers", doc ? (int)zen_document_layer_count(doc) : 0);
    zen_widget_set_text(g_label, text);
    zen_widget_set_value(g_slider, 42); /* no on_change */
    zen_widget_set_value(g_progress, 0.5);
    ++g_state.refreshed;
}

static void draw(void* user, zen_widget* canvas, zen_painter* p) {
    double w, h;
    static zen_color pixels[4] = {{255, 0, 0, 255}, {0, 255, 0, 255}, {0, 0, 255, 255}, {0, 0, 0, 255}};
    zen_bitmap bitmap = {2, 2, 2, pixels};
    (void)user;
    (void)canvas;
    zen_draw_size(p, &w, &h);
    zen_draw_rect(p, 0, 0, w, h, zen_theme_color(ZEN_THEME_SURFACE), 1);
    zen_draw_rect(p, 10, 10, 20, 20, (zen_color){0, 0, 255, 255}, 1); /* red square */
    zen_draw_rect(p, 0, 0, w, h, zen_theme_color(ZEN_THEME_BORDER), 0);
    zen_draw_line(p, 0, h - 1, w, h - 1, zen_theme_color(ZEN_THEME_ACCENT), 2);
    zen_draw_ellipse(p, 40, 10, 20, 20, (zen_color){0, 255, 0, 255}, 1);
    zen_draw_text(p, 70, 10, "Canvas", zen_theme_color(ZEN_THEME_TEXT));
    zen_draw_bitmap(p, 140, 10, 20, 20, &bitmap);
    g_state.canvas_width = (int)w;
    ++g_state.drawn;
}

static void canvas_down(void* user, zen_widget* canvas, const zen_pointer_event* e) {
    (void)user;
    ++g_state.canvas_down;
    g_state.canvas_x = e->x;
    g_state.canvas_y = e->y;
    zen_widget_update(canvas);
}

static void canvas_up(void* user, zen_widget* canvas, const zen_pointer_event* e) {
    (void)user;
    (void)canvas;
    (void)e;
    ++g_state.canvas_up;
}

static int32_t canvas_key(void* user, zen_widget* canvas, const zen_key_event* e) {
    (void)user;
    (void)canvas;
    if (e->key == ZEN_KEY_NONE && e->text[0]) {
        strncpy(g_state.canvas_text, e->text, sizeof g_state.canvas_text - 1);
        return 1;
    }
    return 0;
}

static void build_panel(void* user, zen_widget* root) {
    static const char* const choices[] = {"One", "Two", "Three"};
    static const char* const items[] = {"Alpha", "Beta"};
    static zen_color pixels[4] = {{255, 255, 255, 255}, {0, 0, 0, 255}, {0, 0, 0, 255}, {255, 255, 255, 255}};
    zen_bitmap image = {2, 2, 2, pixels};
    zen_canvas_desc canvas;
    zen_widget *group, *row, *grid, *tabs, *tab, *tree;
    int32_t top;
    (void)user;
    ++g_state.panel_built;
    group = zen_ui_group(root, "Layer");
    named(group, "group");
    g_label = zen_ui_text(group, "Nothing yet");
    named(g_label, "label");
    row = zen_ui_row(group);
    named(zen_ui_button(row, "Refresh", on_refresh, NULL), "refresh");
    named(zen_ui_toggle(row, "Live", 1, on_change, "toggle"), "toggle");
    g_slider = zen_ui_slider(root, "Strength", 0, 100, 25, 0, ZEN_SLIDER_HUE, on_change, "slider");
    named(g_slider, "slider");
    named(zen_ui_number(root, "Radius", 0, 10, 2.5, 1, on_change, "number"), "number");
    named(zen_ui_text_field(root, "Name", "abc", on_change, "text"), "textField");
    named(zen_ui_choice(root, "Mode", choices, 3, 1, on_change, "choice"), "choice");
    named(zen_ui_color(root, "Tint", (zen_color){30, 20, 10, 255}, 0, on_change, "color"), "color");
    named(zen_ui_angle(root, "Angle", 30, on_change, "angle"), "angle");
    named(zen_ui_pan(root, "Center", 0.5, -0.5, on_change, "pan"), "pan");
    named(zen_ui_list(root, items, 2, 0, on_change, "list"), "list");
    tree = zen_ui_tree(root, on_change, "tree");
    named(tree, "tree");
    top = zen_widget_add_item(tree, -1, "Root");
    zen_widget_add_item(tree, top, "Child");
    named(zen_ui_image(root, &image), "image");
    g_progress = zen_ui_progress(root, 0.25);
    named(g_progress, "progress");
    grid = zen_ui_grid(root, 2);
    named(grid, "grid");
    zen_ui_text(grid, "A");
    zen_ui_text(grid, "B");
    zen_ui_text(grid, "C");
    tabs = zen_ui_tabs(root);
    named(tabs, "tabs");
    tab = zen_ui_tab(tabs, "First");
    zen_ui_text(tab, "On the first tab");
    zen_ui_tab(tabs, "Second");
    memset(&canvas, 0, sizeof canvas);
    canvas.size = sizeof canvas;
    canvas.width = 200;
    canvas.height = 60;
    canvas.draw = draw;
    canvas.pointer_down = canvas_down;
    canvas.pointer_up = canvas_up;
    canvas.key = canvas_key;
    named(zen_ui_canvas(root, &canvas), "canvas");
    /* Wrong uses: a control is no container, NULL parent */
    g_state.bad_parent = zen_ui_text(g_label, "x") == NULL && zen_ui_text(NULL, "x") == NULL;
}

static zen_widget* g_dialog_slider;

static void dialog_ok(void* user, zen_widget* w) {
    (void)user;
    g_state.dialog_value = zen_widget_value(g_dialog_slider);
    zen_close_dialog(w, 1);
}

static void build_dialog(void* user, zen_widget* root) {
    (void)user;
    zen_ui_text(root, "Choose a value.");
    g_dialog_slider = zen_ui_slider(root, "Value", 0, 10, 3, 1, ZEN_SLIDER_PLAIN, NULL, NULL);
    named(g_dialog_slider, "dialogSlider");
    named(zen_ui_button(root, "Use", dialog_ok, NULL), "dialogUse");
}

static void run_dialog(void* user) {
    (void)user;
    g_state.dialog_result = zen_run_dialog(g_plugin, "Test Dialog", build_dialog, NULL, "Apply");
    /* The dialog is gone: its building blocks are ignored now. */
    zen_widget_set_value(g_dialog_slider, 1);
    g_state.after_close = zen_widget_value(g_dialog_slider);
}

static void run_show_panel(void* user) {
    (void)user;
    zen_show_panel(g_plugin, "inspector", 1);
}

static void on_setting(void* user, zen_widget* w) {
    (void)user;
    zen_set_setting_number(g_plugin, "fancy", zen_widget_value(w));
}

static void build_settings(void* user, zen_widget* root) {
    (void)user;
    ++g_state.settings_built;
    zen_ui_text(root, "Settings of the full test plugin.");
    named(zen_ui_toggle(root, "Fancy mode", zen_setting_number(g_plugin, "fancy", 0) != 0, on_setting, NULL), "fancy");
}

static int register_ui(zen_plugin* plugin) {
    zen_panel_desc panel;
    zen_settings_page_desc page;
    memset(&panel, 0, sizeof panel);
    panel.size = sizeof panel;
    panel.id = "inspector";
    panel.title = "Test Inspector";
    panel.icon = "icons/generate.svg";
    panel.build = build_panel;
    if (zen_register_panel(plugin, &panel) != 0) {
        return 1;
    }
    memset(&page, 0, sizeof page);
    page.size = sizeof page;
    page.id = "settings";
    page.title = "Full Test";
    page.build = build_settings;
    if (zen_register_settings_page(plugin, &page) != 0) {
        return 2;
    }
    if (command(plugin, "dialog", "Test Dialog", NULL, 0, run_dialog, NULL) ||
        command(plugin, "show-panel", "Test Show Panel", NULL, 0, run_show_panel, NULL)) {
        return 3;
    }
    return 0;
}

/* --- Start and stop --------------------------------------------------------------------------- */

int zen_plugin_init(zen_plugin* plugin) {
    int result;
    g_plugin = plugin;
    ++g_state.started;
    if ((result = register_effects(plugin)) != 0) {
        return 10 + result;
    }
    if ((result = register_formats(plugin)) != 0) {
        return 20 + result;
    }
    if ((result = register_commands(plugin)) != 0) {
        return 30 + result;
    }
    if ((result = register_tools(plugin)) != 0) {
        return 40 + result;
    }
    if ((result = register_ui(plugin)) != 0) {
        return 50 + result;
    }
    return 0;
}

void zen_plugin_shutdown(zen_plugin* plugin) {
    (void)plugin;
    ++g_state.stopped;
}
