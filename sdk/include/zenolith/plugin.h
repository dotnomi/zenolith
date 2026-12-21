/* SPDX-License-Identifier: MIT */
/* Generated from sdk/api/plugin-api.json by tools/scripts/plugin_api.py - do not edit. */
/*
 * The plugin API of Zenolith. This header is the complete API: what is not declared here is
 * not part of it. It is MIT-licensed so that plugins under any license can include it; see
 * PLUGIN-EXCEPTION.md for how plugins may be combined with Zenolith, and sdk/API-POLICY.md
 * for how the API changes. Build plugins with -lzenolith-plugin.
 */
#ifndef ZENOLITH_PLUGIN_H
#define ZENOLITH_PLUGIN_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define ZEN_PLUGIN_API_MAJOR 1
#define ZEN_PLUGIN_API_MINOR 0

#if defined(__GNUC__) || defined(__clang__)
#define ZEN_PLUGIN_EXPORT __attribute__((visibility("default")))
#if defined(ZEN_PLUGIN_BUILDING_HOST)
#define ZEN_DEPRECATED(message)
#else
#define ZEN_DEPRECATED(message) __attribute__((deprecated(message)))
#endif
#else
#define ZEN_PLUGIN_EXPORT
#define ZEN_DEPRECATED(message)
#endif

/* --- Types ---------------------------------------------------------------------------- */

/* --- Basics ------------------------------------------------------------------------------- */

/**
 * A loaded plugin. Zenolith creates one per plugin and passes it to zen_plugin_init; host
 * functions that act for a plugin take it as their first argument.
 * Since plugin API 1.0.
 */
typedef struct zen_plugin zen_plugin;

/**
 * Importance of a log message.
 * Since plugin API 1.0.
 */
typedef enum zen_log_level {
    /** Details for plugin developers; written only with --plugin-dev. */
    ZEN_LOG_DEBUG = 0,
    /** Normal progress. */
    ZEN_LOG_INFO = 1,
    /** Something went wrong, the plugin carries on. */
    ZEN_LOG_WARNING = 2,
    /** Something failed. */
    ZEN_LOG_ERROR = 3,
} zen_log_level;

/**
 * Describes a plugin. Returned by zen_plugin_query; must stay valid while the plugin is
 * loaded. Set size to sizeof(zen_plugin_info) and api_major/api_minor to
 * ZEN_PLUGIN_API_MAJOR/ZEN_PLUGIN_API_MINOR of the header you build against. New fields are
 * only ever added at the end.
 * Since plugin API 1.0.
 */
typedef struct zen_plugin_info {
    /** sizeof(zen_plugin_info) of the header the plugin was built with. */
    uint32_t size;
    /** ZEN_PLUGIN_API_MAJOR at build time. */
    uint32_t api_major;
    /** ZEN_PLUGIN_API_MINOR at build time: the oldest Zenolith that can load the plugin. */
    uint32_t api_minor;
    /** Stable reverse-domain ID, e.g. "org.example.glow"; letters, digits, '.', '-' and '_'. */
    const char* id;
    /** Display name in English. */
    const char* name;
    /** Version of the plugin, e.g. "1.2.0". */
    const char* version;
    /** Author or organization. */
    const char* author;
    /** SPDX license identifier of the plugin, e.g. "MIT". */
    const char* license;
    /** Web page of the plugin, or NULL. */
    const char* homepage;
    /** One or two sentences in English, or NULL. */
    const char* description;
} zen_plugin_info;

/* --- Images ------------------------------------------------------------------------------- */

/**
 * One pixel or color: 8 bits per channel in the order blue, green, red, alpha, sRGB, not
 * premultiplied (the memory layout of Zenolith's images).
 * Since plugin API 1.0.
 */
typedef struct zen_color {
    /** Blue. */
    uint8_t b;
    /** Green. */
    uint8_t g;
    /** Red. */
    uint8_t r;
    /** Alpha: 0 transparent, 255 opaque. */
    uint8_t a;
} zen_color;

/**
 * A rectangle in pixels; right and bottom edges are exclusive.
 * Since plugin API 1.0.
 */
typedef struct zen_rect {
    /** Left edge. */
    int32_t x;
    /** Top edge. */
    int32_t y;
    /** Width. */
    int32_t width;
    /** Height. */
    int32_t height;
} zen_rect;

/**
 * A point with fractional coordinates.
 * Since plugin API 1.0.
 */
typedef struct zen_point {
    /** Horizontal position. */
    double x;
    /** Vertical position. */
    double y;
} zen_point;

/**
 * Pixels in memory, row after row. Whoever creates it owns the pixels. Its layout never
 * changes.
 * Since plugin API 1.0.
 */
typedef struct zen_bitmap {
    /** Width in pixels. */
    int32_t width;
    /** Height in pixels. */
    int32_t height;
    /** Distance from one row to the next, in pixels (at least width). */
    int32_t stride;
    /** First pixel of the top row. */
    zen_color* pixels;
} zen_bitmap;

/* --- Properties --------------------------------------------------------------------------- */

/**
 * Collects the values an effect or file format asks for; Zenolith builds the dialog from them
 * (sliders, angle wheel, center field, choices, check boxes, colors). Only valid during the
 * describe callback.
 * Since plugin API 1.0.
 */
typedef struct zen_properties zen_properties;

/**
 * The values the user chose for a zen_properties description. Only valid during the callback
 * that receives them.
 * Since plugin API 1.0.
 */
typedef struct zen_values zen_values;

/**
 * Background of a slider.
 * Since plugin API 1.0.
 */
typedef enum zen_slider_style {
    /** Plain track. */
    ZEN_SLIDER_PLAIN = 0,
    /** Rainbow of hues. */
    ZEN_SLIDER_HUE = 1,
    /** Gray to full color. */
    ZEN_SLIDER_SATURATION = 2,
    /** Black to white. */
    ZEN_SLIDER_LIGHTNESS = 3,
    /** Blue to orange. */
    ZEN_SLIDER_TEMPERATURE = 4,
    /** Green to magenta. */
    ZEN_SLIDER_TINT = 5,
} zen_slider_style;

/**
 * Adds the values an effect or file format asks for to `properties` (zen_properties_add_*).
 * Since plugin API 1.0.
 */
typedef void (*zen_describe_fn)(void* user, zen_properties* properties);

/* --- Effects ------------------------------------------------------------------------------ */

/**
 * One run of an effect, for zen_render_cancelled.
 * Since plugin API 1.0.
 */
typedef struct zen_render zen_render;

/**
 * What an effect may know about where it runs. Zenolith fills it; new fields are only added at
 * the end.
 * Since plugin API 1.0.
 */
typedef struct zen_effect_env {
    /** sizeof(zen_effect_env) of the running Zenolith. */
    uint32_t size;
    /** Primary color. */
    zen_color primary;
    /** Secondary color. */
    zen_color secondary;
    /** Width of the image. */
    int32_t image_width;
    /** Height of the image. */
    int32_t image_height;
    /** Bounds of the selection, or the whole image if nothing is selected. */
    zen_rect bounds;
} zen_effect_env;

/**
 * One piece of work for an effect: compute `rect` of `target` from `source`. Zenolith fills
 * it; new fields are only added at the end.
 * Since plugin API 1.0.
 */
typedef struct zen_render_args {
    /** sizeof(zen_render_args) of the running Zenolith. */
    uint32_t size;
    /** The whole layer before the effect; read only. */
    const zen_bitmap* source;
    /** Where the result goes; same size as source. Only write inside rect. */
    zen_bitmap* target;
    /** The rows to compute. */
    zen_rect rect;
    /** Values the user chose. */
    const zen_values* values;
    /** Colors, image size and selection bounds. */
    const zen_effect_env* env;
    /** What prepare returned, or NULL. */
    void* prepared;
    /** For zen_render_cancelled. */
    zen_render* job;
} zen_render_args;

/**
 * Runs once per run before rendering, e.g. to build a histogram or a table. Returns data for
 * render, or NULL. Runs on a worker thread.
 * Since plugin API 1.0.
 */
typedef void* (*zen_effect_prepare_fn)(void* user, const zen_bitmap* source, const zen_values* values, const zen_effect_env* env);

/**
 * Frees what prepare returned.
 * Since plugin API 1.0.
 */
typedef void (*zen_effect_release_fn)(void* user, void* prepared);

/**
 * Computes args->rect. Called at the same time on several threads for different rows: must be
 * thread-safe and must not call functions that need the main thread.
 * Since plugin API 1.0.
 */
typedef void (*zen_effect_render_fn)(void* user, const zen_render_args* args);

/**
 * Describes an effect or adjustment for zen_register_effect. Set size to
 * sizeof(zen_effect_desc); new fields are only added at the end.
 * Since plugin API 1.0.
 */
typedef struct zen_effect_desc {
    /** sizeof(zen_effect_desc) of the header the plugin was built with. */
    uint32_t size;
    /** ID, unique within the plugin, e.g. "glow". */
    const char* id;
    /** Menu entry and history step, without "…". */
    const char* name;
    /** "Adjustments", or a submenu of Effects such as "Blurs" or "Stylize"; another name adds a submenu. */
    const char* category;
    /** Non-zero: the menu entry ends in "…" and a dialog with the properties opens. */
    int32_t has_dialog;
    /** Keyboard shortcut such as "Ctrl+Shift+K", or NULL. Ignored if Zenolith already uses it. */
    const char* shortcut;
    /** Describes the values of the dialog, or NULL. */
    zen_describe_fn describe;
    /** Optional preparation, or NULL. */
    zen_effect_prepare_fn prepare;
    /** Frees what prepare returned, or NULL. */
    zen_effect_release_fn release;
    /** Computes the effect. Required. */
    zen_effect_render_fn render;
    /** Passed to every callback. */
    void* user;
} zen_effect_desc;

/* --- Documents ---------------------------------------------------------------------------- */

/**
 * An image with layers. Documents that Zenolith passes to a callback are only valid during
 * that callback.
 * Since plugin API 1.0.
 */
typedef struct zen_document zen_document;

/**
 * How a layer is mixed with the layers below it.
 * Since plugin API 1.0.
 */
typedef enum zen_blend_mode {
    ZEN_BLEND_NORMAL = 0,
    ZEN_BLEND_MULTIPLY = 1,
    ZEN_BLEND_ADDITIVE = 2,
    ZEN_BLEND_COLOR_BURN = 3,
    ZEN_BLEND_COLOR_DODGE = 4,
    ZEN_BLEND_REFLECT = 5,
    ZEN_BLEND_GLOW = 6,
    ZEN_BLEND_OVERLAY = 7,
    ZEN_BLEND_DIFFERENCE = 8,
    ZEN_BLEND_NEGATION = 9,
    ZEN_BLEND_LIGHTEN = 10,
    ZEN_BLEND_DARKEN = 11,
    ZEN_BLEND_SCREEN = 12,
    ZEN_BLEND_XOR = 13,
} zen_blend_mode;

/* --- File formats ------------------------------------------------------------------------- */

/**
 * Where a file format reports why it failed, with zen_error_set.
 * Since plugin API 1.0.
 */
typedef struct zen_error zen_error;

/**
 * Where a file format writes the saved file, with zen_output_write.
 * Since plugin API 1.0.
 */
typedef struct zen_output zen_output;

/**
 * Non-zero if the first bytes of a file belong to this format. Files without a known signature
 * are recognized by their extension.
 * Since plugin API 1.0.
 */
typedef int32_t (*zen_matches_fn)(void* user, const uint8_t* head, size_t size);

/**
 * Reads a file. Returns a document from zen_document_create (Zenolith takes it over), or NULL
 * after zen_error_set. May run on a worker thread.
 * Since plugin API 1.0.
 */
typedef zen_document* (*zen_load_fn)(void* user, const uint8_t* data, size_t size, zen_error* error);

/**
 * Writes `document` with zen_output_write. Returns 0, or non-zero after zen_error_set. May run
 * on a worker thread.
 * Since plugin API 1.0.
 */
typedef int32_t (*zen_save_fn)(void* user, const zen_document* document, const zen_values* options, zen_output* output, zen_error* error);

/**
 * Describes a file format for zen_register_file_type. Set size to sizeof(zen_file_type_desc);
 * new fields are only added at the end.
 * Since plugin API 1.0.
 */
typedef struct zen_file_type_desc {
    /** sizeof(zen_file_type_desc) of the header the plugin was built with. */
    uint32_t size;
    /** ID, unique within the plugin, e.g. "qoi". */
    const char* id;
    /** Name in the file dialogs, e.g. "QOI". */
    const char* name;
    /** File extensions without dot, lowercase, NULL-terminated; the first is the default. */
    const char* const* extensions;
    /** MIME types, NULL-terminated, or NULL. */
    const char* const* mime_types;
    /** Non-zero if the format keeps layers; otherwise Zenolith asks before flattening. */
    int32_t supports_layers;
    /** Recognizes the format by its first bytes, or NULL. */
    zen_matches_fn matches;
    /** Reads files. Required. */
    zen_load_fn load;
    /** Writes files, or NULL if the format can only be opened. */
    zen_save_fn save;
    /** Describes the save options dialog, or NULL for none. */
    zen_describe_fn describe_options;
    /** Passed to every callback. */
    void* user;
} zen_file_type_desc;

/* --- Commands ----------------------------------------------------------------------------- */

/**
 * Runs a command (main thread).
 * Since plugin API 1.0.
 */
typedef void (*zen_command_fn)(void* user);

/**
 * Non-zero if the command can run now; asked whenever menus and buttons are updated, so keep
 * it quick.
 * Since plugin API 1.0.
 */
typedef int32_t (*zen_enabled_fn)(void* user);

/**
 * Describes a command for zen_register_command. Set size to sizeof(zen_command_desc); new
 * fields are only added at the end.
 * Since plugin API 1.0.
 */
typedef struct zen_command_desc {
    /** sizeof(zen_command_desc) of the header the plugin was built with. */
    uint32_t size;
    /** ID, unique within the plugin, e.g. "export-all". */
    const char* id;
    /** Text in menus and the tooltip of buttons. */
    const char* name;
    /** "icons/x.svg" in the plugin folder (24×24 line icon), the name of a built-in icon, or NULL. */
    const char* icon;
    /** Keyboard shortcut such as "Ctrl+Alt+E", or NULL. Ignored if Zenolith already uses it. */
    const char* shortcut;
    /** Non-zero: only available while a document is open. */
    int32_t needs_document;
    /** Non-zero: the menu entry ends in "…". */
    int32_t opens_dialog;
    /** Runs the command. Required. */
    zen_command_fn run;
    /** Decides when the command is available, or NULL. */
    zen_enabled_fn enabled;
    /** Passed to every callback. */
    void* user;
} zen_command_desc;

/* --- Events ------------------------------------------------------------------------------- */

/**
 * Something that happened in Zenolith.
 * Since plugin API 1.0.
 */
typedef enum zen_event_type {
    /** A document was opened or created. */
    ZEN_EVENT_DOCUMENT_OPENED = 1,
    /** A document is being closed; `document` is still valid. */
    ZEN_EVENT_DOCUMENT_CLOSED = 2,
    /** Another document is shown, or none (`document` NULL). */
    ZEN_EVENT_DOCUMENT_ACTIVATED = 3,
    /** Pixels, layers or the size of the shown document changed. */
    ZEN_EVENT_DOCUMENT_CHANGED = 4,
    /** A document was saved; `text` is the path. */
    ZEN_EVENT_DOCUMENT_SAVED = 5,
    /** The selection of the shown document changed. */
    ZEN_EVENT_SELECTION_CHANGED = 6,
    /** Another tool was chosen; `text` is its ID. */
    ZEN_EVENT_TOOL_CHANGED = 7,
    /** The primary or secondary color changed. */
    ZEN_EVENT_COLORS_CHANGED = 8,
} zen_event_type;

/**
 * An event for zen_subscribe. Only valid during the callback; new fields are only added at the
 * end.
 * Since plugin API 1.0.
 */
typedef struct zen_event {
    /** sizeof(zen_event) of the running Zenolith. */
    uint32_t size;
    /** What happened. */
    zen_event_type type;
    /** The document concerned, or NULL. */
    zen_document* document;
    /** Path or tool ID (see zen_event_type), or NULL. */
    const char* text;
} zen_event;

/**
 * Called on the main thread for each event subscribed to.
 * Since plugin API 1.0.
 */
typedef void (*zen_event_fn)(void* user, const zen_event* event);

/* --- Status bar and messages -------------------------------------------------------------- */

/**
 * A text in the status bar, from zen_add_status_item.
 * Since plugin API 1.0.
 */
typedef struct zen_status_item zen_status_item;

/* --- Tools -------------------------------------------------------------------------------- */

/**
 * Where a tool works: the image view. Only valid during the callback that receives it.
 * Since plugin API 1.0.
 */
typedef struct zen_tool_context zen_tool_context;

/**
 * Mouse pointer over the image.
 * Since plugin API 1.0.
 */
typedef enum zen_cursor {
    ZEN_CURSOR_ARROW = 0,
    ZEN_CURSOR_CROSSHAIR = 1,
    ZEN_CURSOR_MOVE = 2,
    ZEN_CURSOR_OPEN_HAND = 3,
    ZEN_CURSOR_CLOSED_HAND = 4,
    ZEN_CURSOR_TEXT = 5,
    ZEN_CURSOR_SIZE_HORIZONTAL = 6,
    ZEN_CURSOR_SIZE_VERTICAL = 7,
} zen_cursor;

/**
 * Mouse button.
 * Since plugin API 1.0.
 */
typedef enum zen_pointer_button {
    ZEN_BUTTON_NONE = 0,
    ZEN_BUTTON_LEFT = 1,
    ZEN_BUTTON_RIGHT = 2,
    ZEN_BUTTON_MIDDLE = 3,
} zen_pointer_button;

/**
 * Keys held down, combined with |.
 * Since plugin API 1.0.
 */
typedef enum zen_modifier {
    ZEN_MODIFIER_SHIFT = 1,
    ZEN_MODIFIER_CTRL = 2,
    ZEN_MODIFIER_ALT = 4,
} zen_modifier;

/**
 * Special keys for zen_key_event.
 * Since plugin API 1.0.
 */
typedef enum zen_key {
    /** A character: see zen_key_event.text. */
    ZEN_KEY_NONE = 0,
    ZEN_KEY_BACKSPACE = 1,
    ZEN_KEY_DELETE = 2,
    ZEN_KEY_LEFT = 3,
    ZEN_KEY_RIGHT = 4,
    ZEN_KEY_UP = 5,
    ZEN_KEY_DOWN = 6,
    ZEN_KEY_HOME = 7,
    ZEN_KEY_END = 8,
    ZEN_KEY_RETURN = 9,
    ZEN_KEY_ESCAPE = 10,
} zen_key;

/**
 * Built-in options a tool can show in the tool bar and read with zen_tool_setting.
 * Since plugin API 1.0.
 */
typedef enum zen_tool_option {
    /** Brush width in pixels. */
    ZEN_TOOL_OPTION_BRUSH_WIDTH = 1,
    /** Hardness in percent. */
    ZEN_TOOL_OPTION_HARDNESS = 2,
    /** Antialiasing: 0 or 1. */
    ZEN_TOOL_OPTION_ANTIALIAS = 3,
    /** Blend mode: a zen_blend_mode, or -1 for overwrite. */
    ZEN_TOOL_OPTION_BLEND = 4,
    /** Tolerance in percent. */
    ZEN_TOOL_OPTION_TOLERANCE = 5,
    /** 0 contiguous, 1 global. */
    ZEN_TOOL_OPTION_FLOOD_MODE = 6,
    /** 0 layer, 1 image. */
    ZEN_TOOL_OPTION_SAMPLING = 7,
    /** 0 replace, 1 union, 2 exclude, 3 intersect, 4 invert. */
    ZEN_TOOL_OPTION_SELECTION_MODE = 8,
    /** Use pen pressure: 0 or 1. */
    ZEN_TOOL_OPTION_PRESSURE = 9,
} zen_tool_option;

/**
 * Mouse or pen over the image. Only valid during the callback; new fields are only added at
 * the end.
 * Since plugin API 1.0.
 */
typedef struct zen_pointer_event {
    /** sizeof(zen_pointer_event) of the running Zenolith. */
    uint32_t size;
    /** Position in image pixels (fractional; may lie outside the image). */
    double x;
    /** Position in image pixels. */
    double y;
    /** The button pressed or released, or the one held while moving. */
    zen_pointer_button button;
    /** zen_modifier values combined with |. */
    uint32_t modifiers;
    /** Pen pressure from 0 to 1; 1 for a mouse. */
    double pressure;
} zen_pointer_event;

/**
 * A key while the tool is active. Only valid during the callback; new fields are only added at
 * the end.
 * Since plugin API 1.0.
 */
typedef struct zen_key_event {
    /** sizeof(zen_key_event) of the running Zenolith. */
    uint32_t size;
    /** A special key, or ZEN_KEY_NONE for characters. */
    zen_key key;
    /** Typed characters (UTF-8) with ZEN_KEY_NONE, otherwise "". */
    const char* text;
    /** zen_modifier values combined with |. */
    uint32_t modifiers;
} zen_key_event;

/**
 * Activating, deactivating, finishing (Enter) or canceling (Esc) a tool.
 * Since plugin API 1.0.
 */
typedef void (*zen_tool_fn)(void* user, zen_tool_context* context);

/**
 * Pressing, moving or releasing the mouse or pen.
 * Since plugin API 1.0.
 */
typedef void (*zen_tool_pointer_fn)(void* user, zen_tool_context* context, const zen_pointer_event* event);

/**
 * A key; return non-zero if the tool used it.
 * Since plugin API 1.0.
 */
typedef int32_t (*zen_tool_key_fn)(void* user, zen_tool_context* context, const zen_key_event* event);

/**
 * Describes a tool for zen_register_tool. Set size to sizeof(zen_tool_desc); new fields are
 * only added at the end.
 * Since plugin API 1.0.
 */
typedef struct zen_tool_desc {
    /** sizeof(zen_tool_desc) of the header the plugin was built with. */
    uint32_t size;
    /** ID, unique within the plugin, e.g. "spray". */
    const char* id;
    /** Name in the Tools panel. */
    const char* name;
    /** "icons/x.svg" in the plugin folder (24×24 line icon) or the name of a built-in icon. Required. */
    const char* icon;
    /** Letter that selects the tool (cycles with built-in tools of the same letter), or 0. */
    char shortcut_key;
    /** Hint in the status bar, or NULL. */
    const char* status_hint;
    /** Options shown in the tool bar, or NULL. */
    const zen_tool_option* options;
    /** Number of options. */
    uint32_t option_count;
    /** The tool was chosen, or NULL. */
    zen_tool_fn activate;
    /** Another tool was chosen, or NULL. */
    zen_tool_fn deactivate;
    /** Button pressed, or NULL. */
    zen_tool_pointer_fn pointer_down;
    /** Moved (with or without a button), or NULL. */
    zen_tool_pointer_fn pointer_move;
    /** Button released, or NULL. */
    zen_tool_pointer_fn pointer_up;
    /** Enter, or before another command runs: finish what is in progress, or NULL. */
    zen_tool_fn commit;
    /** Esc: drop what is in progress, or NULL. */
    zen_tool_fn cancel;
    /** Keys, or NULL. */
    zen_tool_key_fn key;
    /** Passed to every callback. */
    void* user;
} zen_tool_desc;

/* --- Panels, dialogs and settings pages --------------------------------------------------- */

/**
 * A building block of a panel, dialog or settings page. Valid while what contains it is open;
 * using it afterwards is ignored.
 * Since plugin API 1.0.
 */
typedef struct zen_widget zen_widget;

/**
 * Fills `root` (a column) with building blocks. Called each time the panel, dialog or page is
 * created.
 * Since plugin API 1.0.
 */
typedef void (*zen_build_fn)(void* user, zen_widget* root);

/**
 * Describes a floating panel for zen_register_panel. Set size to sizeof(zen_panel_desc); new
 * fields are only added at the end.
 * Since plugin API 1.0.
 */
typedef struct zen_panel_desc {
    /** sizeof(zen_panel_desc) of the header the plugin was built with. */
    uint32_t size;
    /** ID, unique within the plugin. */
    const char* id;
    /** Title of the panel. */
    const char* title;
    /** "icons/x.svg" in the plugin folder or the name of a built-in icon, for the button in the title bar that shows and hides the panel. Required. */
    const char* icon;
    /** Fills the panel. Required. */
    zen_build_fn build;
    /** Passed to build. */
    void* user;
} zen_panel_desc;

/**
 * Describes a page in Settings for zen_register_settings_page. Set size to
 * sizeof(zen_settings_page_desc); new fields are only added at the end.
 * Since plugin API 1.0.
 */
typedef struct zen_settings_page_desc {
    /** sizeof(zen_settings_page_desc) of the header the plugin was built with. */
    uint32_t size;
    /** ID, unique within the plugin. */
    const char* id;
    /** Name in the list of pages. */
    const char* title;
    /** "icons/x.svg" in the plugin folder or the name of a built-in icon, or NULL. */
    const char* icon;
    /** Fills the page; store changes right away (zen_set_setting_*). Required. */
    zen_build_fn build;
    /** Passed to build. */
    void* user;
} zen_settings_page_desc;

/* --- Building blocks ---------------------------------------------------------------------- */

/**
 * The user clicked or changed a building block (main thread).
 * Since plugin API 1.0.
 */
typedef void (*zen_widget_fn)(void* user, zen_widget* widget);

/* --- Drawing ------------------------------------------------------------------------------ */

/**
 * Draws on a canvas building block. Only valid during the draw callback.
 * Since plugin API 1.0.
 */
typedef struct zen_painter zen_painter;

/**
 * Colors of the current theme, so that drawings fit light and dark mode.
 * Since plugin API 1.0.
 */
typedef enum zen_theme_role {
    /** Background of panels. */
    ZEN_THEME_BACKGROUND = 0,
    /** Background of fields. */
    ZEN_THEME_SURFACE = 1,
    /** Text. */
    ZEN_THEME_TEXT = 2,
    /** Less important text. */
    ZEN_THEME_SECONDARY_TEXT = 3,
    /** Lines and borders. */
    ZEN_THEME_BORDER = 4,
    /** Accent color of the user. */
    ZEN_THEME_ACCENT = 5,
} zen_theme_role;

/**
 * Draws the canvas (coordinates in its pixels, 0, 0 at the top left).
 * Since plugin API 1.0.
 */
typedef void (*zen_draw_fn)(void* user, zen_widget* canvas, zen_painter* painter);

/**
 * Mouse or pen on the canvas; x and y are in canvas pixels.
 * Since plugin API 1.0.
 */
typedef void (*zen_canvas_pointer_fn)(void* user, zen_widget* canvas, const zen_pointer_event* event);

/**
 * A key while the canvas has the focus; return non-zero if it was used.
 * Since plugin API 1.0.
 */
typedef int32_t (*zen_canvas_key_fn)(void* user, zen_widget* canvas, const zen_key_event* event);

/**
 * Describes a canvas for zen_ui_canvas. Set size to sizeof(zen_canvas_desc); new fields are
 * only added at the end.
 * Since plugin API 1.0.
 */
typedef struct zen_canvas_desc {
    /** sizeof(zen_canvas_desc) of the header the plugin was built with. */
    uint32_t size;
    /** Preferred width in pixels. */
    int32_t width;
    /** Preferred (and minimal) height in pixels. */
    int32_t height;
    /** Draws the canvas. Required. */
    zen_draw_fn draw;
    /** Button pressed, or NULL. */
    zen_canvas_pointer_fn pointer_down;
    /** Moved while a button is held, or NULL. */
    zen_canvas_pointer_fn pointer_move;
    /** Button released, or NULL. */
    zen_canvas_pointer_fn pointer_up;
    /** Keys, or NULL. */
    zen_canvas_key_fn key;
    /** Passed to every callback. */
    void* user;
} zen_canvas_desc;

/* --- Functions of Zenolith ------------------------------------------------------------ */

/* --- Basics ------------------------------------------------------------------------------- */

/**
 * The plugin API version of the running Zenolith. Either pointer may be NULL.
 * Since plugin API 1.0.
 */
void zen_api_version(uint32_t* major, uint32_t* minor);

/**
 * Version of the running Zenolith, e.g. "2027.3.412" or "2027.3.412+nightly.5.1a2b3c4". For
 * messages only: test features with zen_api_version.
 * Since plugin API 1.0.
 */
const char* zen_host_version(void);

/**
 * Writes a message (UTF-8) to the log of Zenolith, marked with the plugin. Messages of level
 * ZEN_LOG_WARNING and above also go into crash reports.
 * Since plugin API 1.0.
 */
void zen_log(zen_plugin* plugin, zen_log_level level, const char* message);

/**
 * Folder the plugin was loaded from (UTF-8, no trailing slash), e.g. to find its own data
 * files. Valid while the plugin is loaded.
 * Since plugin API 1.0.
 */
const char* zen_plugin_directory(zen_plugin* plugin);

/**
 * Language of the user interface as a code such as "de" or "en".
 * Since plugin API 1.0.
 */
const char* zen_language(void);

/**
 * `text` translated with translations/<language>.json of the plugin folder ({"English":
 * "Translation"}), or `text` itself. The result stays valid while the plugin is loaded.
 * Since plugin API 1.0.
 */
const char* zen_tr(zen_plugin* plugin, const char* text);

/**
 * A setting stored for the plugin, or `fallback`. Valid until the setting is read again.
 * Since plugin API 1.0.
 */
const char* zen_setting_string(zen_plugin* plugin, const char* key, const char* fallback);

/**
 * Stores a setting for the plugin; NULL removes it.
 * Since plugin API 1.0.
 */
void zen_set_setting_string(zen_plugin* plugin, const char* key, const char* value);

/**
 * A number stored for the plugin, or `fallback`.
 * Since plugin API 1.0.
 */
double zen_setting_number(zen_plugin* plugin, const char* key, double fallback);

/**
 * Stores a number for the plugin.
 * Since plugin API 1.0.
 */
void zen_set_setting_number(zen_plugin* plugin, const char* key, double value);

/* --- Properties --------------------------------------------------------------------------- */

/**
 * Whole number with a slider and a number field.
 * Since plugin API 1.0.
 */
void zen_properties_add_int(zen_properties* properties, const char* id, const char* label, int32_t minimum, int32_t maximum, int32_t value);

/**
 * Decimal number with a slider and a number field showing `decimals` decimals.
 * Since plugin API 1.0.
 */
void zen_properties_add_double(zen_properties* properties, const char* id, const char* label, double minimum, double maximum, double value, int32_t decimals);

/**
 * Angle in degrees (-180 to 180) with an angle wheel.
 * Since plugin API 1.0.
 */
void zen_properties_add_angle(zen_properties* properties, const char* id, const char* label, double degrees);

/**
 * Center or offset: two values from -1 to 1 (0 is the middle) with a field showing the image.
 * Since plugin API 1.0.
 */
void zen_properties_add_pan(zen_properties* properties, const char* id, const char* label, double x, double y);

/**
 * One of `count` choices, shown as a drop-down list; the value is the index.
 * Since plugin API 1.0.
 */
void zen_properties_add_choice(zen_properties* properties, const char* id, const char* label, const char* const* choices, uint32_t count, int32_t index);

/**
 * Check box.
 * Since plugin API 1.0.
 */
void zen_properties_add_bool(zen_properties* properties, const char* id, const char* label, int32_t value);

/**
 * Color with a color wheel; non-zero `alpha` also offers transparency.
 * Since plugin API 1.0.
 */
void zen_properties_add_color(zen_properties* properties, const char* id, const char* label, zen_color value, int32_t alpha);

/**
 * Random seed with a button that picks a new one (e.g. "Reseed").
 * Since plugin API 1.0.
 */
void zen_properties_add_seed(zen_properties* properties, const char* id, const char* button);

/**
 * A line of explanatory text.
 * Since plugin API 1.0.
 */
void zen_properties_add_note(zen_properties* properties, const char* text);

/**
 * Shows the value `id` on the tab named `tab`; values without a tab come first.
 * Since plugin API 1.0.
 */
void zen_properties_set_tab(zen_properties* properties, const char* id, const char* tab);

/**
 * Background of the slider of `id`.
 * Since plugin API 1.0.
 */
void zen_properties_set_style(zen_properties* properties, const char* id, zen_slider_style style);

/**
 * The value `id` can only be changed while the check box `flag` is checked.
 * Since plugin API 1.0.
 */
void zen_properties_enable_when(zen_properties* properties, const char* id, const char* flag);

/**
 * A number, angle, choice index or check box (0 or 1).
 * Since plugin API 1.0.
 */
double zen_values_number(const zen_values* values, const char* id);

/**
 * A whole number, choice index or check box (0 or 1).
 * Since plugin API 1.0.
 */
int32_t zen_values_int(const zen_values* values, const char* id);

/**
 * A color.
 * Since plugin API 1.0.
 */
zen_color zen_values_color(const zen_values* values, const char* id);

/**
 * A center or offset.
 * Since plugin API 1.0.
 */
zen_point zen_values_point(const zen_values* values, const char* id);

/**
 * A random seed.
 * Since plugin API 1.0.
 */
uint32_t zen_values_seed(const zen_values* values, const char* id);

/* --- Effects ------------------------------------------------------------------------------ */

/**
 * Adds an effect to the Adjustments or Effects menu. Only during zen_plugin_init. Returns 0,
 * or -1 if the description is incomplete (see the log).
 * Since plugin API 1.0.
 */
int32_t zen_register_effect(zen_plugin* plugin, const zen_effect_desc* effect);

/**
 * Non-zero once the user canceled or changed a value: return from render as soon as possible.
 * Since plugin API 1.0.
 */
int32_t zen_render_cancelled(const zen_render_args* args);

/* --- Documents ---------------------------------------------------------------------------- */

/**
 * A new document without layers (1 to 65535 pixels per side), or NULL. Free it with
 * zen_document_destroy unless it is handed to Zenolith.
 * Since plugin API 1.0.
 */
zen_document* zen_document_create(int32_t width, int32_t height);

/**
 * Frees a document from zen_document_create. Does nothing for documents of Zenolith.
 * Since plugin API 1.0.
 */
void zen_document_destroy(zen_document* document);

/**
 * Width in pixels.
 * Since plugin API 1.0.
 */
int32_t zen_document_width(const zen_document* document);

/**
 * Height in pixels.
 * Since plugin API 1.0.
 */
int32_t zen_document_height(const zen_document* document);

/**
 * Resolution in pixels per inch.
 * Since plugin API 1.0.
 */
void zen_document_dpi(const zen_document* document, double* x, double* y);

/**
 * Sets the resolution in pixels per inch.
 * Since plugin API 1.0.
 */
void zen_document_set_dpi(zen_document* document, double x, double y);

/**
 * Number of layers; layer 0 is the bottom one.
 * Since plugin API 1.0.
 */
int32_t zen_document_layer_count(const zen_document* document);

/**
 * Index of the layer the user works on.
 * Since plugin API 1.0.
 */
int32_t zen_document_active_layer(const zen_document* document);

/**
 * Makes a layer the one the user works on.
 * Since plugin API 1.0.
 */
void zen_document_set_active_layer(zen_document* document, int32_t index);

/**
 * Adds a transparent layer at `index` (-1 = on top). Returns its index, or -1.
 * Since plugin API 1.0.
 */
int32_t zen_document_add_layer(zen_document* document, const char* name, int32_t index);

/**
 * Removes a layer; the last layer cannot be removed. Returns 0, or -1.
 * Since plugin API 1.0.
 */
int32_t zen_document_remove_layer(zen_document* document, int32_t index);

/**
 * Mixes all visible layers into `target`, which must have the size of the document. Returns 0,
 * or -1.
 * Since plugin API 1.0.
 */
int32_t zen_document_render(const zen_document* document, zen_bitmap* target);

/**
 * Non-zero if something is selected; `bounds` (may be NULL) receives the bounds of the
 * selection.
 * Since plugin API 1.0.
 */
int32_t zen_document_selection(const zen_document* document, zen_rect* bounds);

/**
 * Selects a rectangle; an empty one selects nothing.
 * Since plugin API 1.0.
 */
void zen_document_select_rect(zen_document* document, zen_rect rect);

/**
 * Name of a layer, valid until the next call on the same thread.
 * Since plugin API 1.0.
 */
const char* zen_layer_name(const zen_document* document, int32_t layer);

/**
 * Renames a layer.
 * Since plugin API 1.0.
 */
void zen_layer_set_name(zen_document* document, int32_t layer, const char* name);

/**
 * Non-zero if the layer is visible.
 * Since plugin API 1.0.
 */
int32_t zen_layer_visible(const zen_document* document, int32_t layer);

/**
 * Shows or hides a layer.
 * Since plugin API 1.0.
 */
void zen_layer_set_visible(zen_document* document, int32_t layer, int32_t visible);

/**
 * Opacity of a layer: 0 transparent, 255 opaque.
 * Since plugin API 1.0.
 */
uint8_t zen_layer_opacity(const zen_document* document, int32_t layer);

/**
 * Sets the opacity of a layer.
 * Since plugin API 1.0.
 */
void zen_layer_set_opacity(zen_document* document, int32_t layer, uint8_t opacity);

/**
 * Blend mode of a layer.
 * Since plugin API 1.0.
 */
zen_blend_mode zen_layer_blend_mode(const zen_document* document, int32_t layer);

/**
 * Sets the blend mode of a layer.
 * Since plugin API 1.0.
 */
void zen_layer_set_blend_mode(zen_document* document, int32_t layer, zen_blend_mode mode);

/**
 * Copies the pixels at x, y (the size of `target`) into `target`; outside the image they are
 * transparent. Returns 0, or -1.
 * Since plugin API 1.0.
 */
int32_t zen_layer_read(const zen_document* document, int32_t layer, int32_t x, int32_t y, zen_bitmap* target);

/**
 * Copies `source` into the layer at x, y; what lies outside the image is left out. Returns 0,
 * or -1.
 * Since plugin API 1.0.
 */
int32_t zen_layer_write(zen_document* document, int32_t layer, int32_t x, int32_t y, const zen_bitmap* source);

/**
 * The document the user sees, or NULL. Valid until control returns to Zenolith. Main thread
 * only.
 * Since plugin API 1.0.
 */
zen_document* zen_active_document(void);

/**
 * Starts changing a document of Zenolith; everything up to zen_document_end_edit becomes one
 * step `name` in the history. Returns 0, or -1 if an edit is already running.
 * Since plugin API 1.0.
 */
int32_t zen_document_begin_edit(zen_document* document, const char* name);

/**
 * Ends the edit: non-zero `keep` adds it to the history, 0 undoes it. Returns 0, or -1 without
 * a running edit.
 * Since plugin API 1.0.
 */
int32_t zen_document_end_edit(zen_document* document, int32_t keep);

/**
 * Shows a document from zen_document_create as a new, unsaved image named `name`; Zenolith
 * takes it over. Returns 0, or -1. Main thread only.
 * Since plugin API 1.0.
 */
int32_t zen_open_document(zen_document* document, const char* name);

/**
 * The primary color.
 * Since plugin API 1.0.
 */
zen_color zen_primary_color(void);

/**
 * The secondary color.
 * Since plugin API 1.0.
 */
zen_color zen_secondary_color(void);

/**
 * Sets the primary color.
 * Since plugin API 1.0.
 */
void zen_set_primary_color(zen_color color);

/**
 * Sets the secondary color.
 * Since plugin API 1.0.
 */
void zen_set_secondary_color(zen_color color);

/* --- File formats ------------------------------------------------------------------------- */

/**
 * Adds a file format to Open and Save As. Only during zen_plugin_init. Returns 0, or -1 if the
 * description is incomplete (see the log).
 * Since plugin API 1.0.
 */
int32_t zen_register_file_type(zen_plugin* plugin, const zen_file_type_desc* type);

/**
 * Tells the user why a file could not be read or written (one sentence, translated by the
 * plugin).
 * Since plugin API 1.0.
 */
void zen_error_set(zen_error* error, const char* message);

/**
 * Appends bytes to the saved file. Returns 0, or -1 if the file would get too large.
 * Since plugin API 1.0.
 */
int32_t zen_output_write(zen_output* output, const void* data, size_t size);

/* --- Commands ----------------------------------------------------------------------------- */

/**
 * Adds a command, which can then be placed in menus and bars. Only during zen_plugin_init.
 * Returns 0, or -1.
 * Since plugin API 1.0.
 */
int32_t zen_register_command(zen_plugin* plugin, const zen_command_desc* command);

/**
 * Puts a command at the end of a menu: "File", "Edit", "View", "Image", "Layers",
 * "Adjustments", "Effects", a submenu such as "Effects/Render", or a new menu. Only during
 * zen_plugin_init. Returns 0, or -1.
 * Since plugin API 1.0.
 */
int32_t zen_add_menu_item(zen_plugin* plugin, const char* command, const char* menu);

/**
 * Puts a button for a command (which needs an icon) at the end of the command bar. Only during
 * zen_plugin_init. Returns 0, or -1.
 * Since plugin API 1.0.
 */
int32_t zen_add_command_bar_button(zen_plugin* plugin, const char* command);

/**
 * Puts a button for a command (which needs an icon) next to the window buttons of the title
 * bar. Only during zen_plugin_init. Returns 0, or -1.
 * Since plugin API 1.0.
 */
int32_t zen_add_title_bar_button(zen_plugin* plugin, const char* command);

/* --- Events ------------------------------------------------------------------------------- */

/**
 * Calls `callback` for every event of `type`. Returns 0, or -1.
 * Since plugin API 1.0.
 */
int32_t zen_subscribe(zen_plugin* plugin, zen_event_type type, zen_event_fn callback, void* user);

/* --- Status bar and messages -------------------------------------------------------------- */

/**
 * Adds an empty text to the status bar. Only during zen_plugin_init. Returns NULL if the ID is
 * used.
 * Since plugin API 1.0.
 */
zen_status_item* zen_add_status_item(zen_plugin* plugin, const char* id);

/**
 * Changes the text and tooltip (may be NULL); an empty text hides the item. Main thread only.
 * Since plugin API 1.0.
 */
void zen_status_item_set_text(zen_status_item* item, const char* text, const char* tooltip);

/**
 * Shows a message the user has to confirm. Main thread only.
 * Since plugin API 1.0.
 */
void zen_show_message(zen_plugin* plugin, const char* title, const char* text);

/* --- Tools -------------------------------------------------------------------------------- */

/**
 * Adds a tool at the end of the Tools panel. Only during zen_plugin_init. Returns 0, or -1.
 * Since plugin API 1.0.
 */
int32_t zen_register_tool(zen_plugin* plugin, const zen_tool_desc* tool);

/**
 * The document the tool works on, or NULL. Change it between zen_document_begin_edit and
 * zen_document_end_edit.
 * Since plugin API 1.0.
 */
zen_document* zen_tool_document(zen_tool_context* context);

/**
 * Zoom: screen pixels per image pixel.
 * Since plugin API 1.0.
 */
double zen_tool_scale(zen_tool_context* context);

/**
 * Sets the mouse pointer over the image.
 * Since plugin API 1.0.
 */
void zen_tool_set_cursor(zen_tool_context* context, zen_cursor cursor);

/**
 * Shows a dashed rectangle over the image (image pixels); a width or height of 0 hides it.
 * Since plugin API 1.0.
 */
void zen_tool_set_overlay_rect(zen_tool_context* context, double x, double y, double width, double height);

/**
 * Shows handles at `points` (image pixels), joined by a dashed line if `connect` is non-zero;
 * 0 points hides them.
 * Since plugin API 1.0.
 */
void zen_tool_set_overlay_points(zen_tool_context* context, const zen_point* points, uint32_t count, int32_t connect);

/**
 * Current value of a built-in tool option (see zen_tool_option).
 * Since plugin API 1.0.
 */
double zen_tool_setting(zen_tool_context* context, zen_tool_option option);

/* --- Panels, dialogs and settings pages --------------------------------------------------- */

/**
 * Adds a floating panel, hidden at first, with a button in the title bar. Only during
 * zen_plugin_init. Returns 0, or -1.
 * Since plugin API 1.0.
 */
int32_t zen_register_panel(zen_plugin* plugin, const zen_panel_desc* panel);

/**
 * Shows or hides a panel of the plugin. Main thread only.
 * Since plugin API 1.0.
 */
void zen_show_panel(zen_plugin* plugin, const char* id, int32_t visible);

/**
 * Adds a page to Settings, after Zenolith's own. Only during zen_plugin_init. Returns 0, or
 * -1.
 * Since plugin API 1.0.
 */
int32_t zen_register_settings_page(zen_plugin* plugin, const zen_settings_page_desc* page);

/**
 * Shows a dialog filled by `build`, with the buttons `ok` (e.g. "Apply"; NULL: "OK") and
 * Cancel. Returns 1 for ok, 0 for Cancel. The building blocks can still be read in `build`'s
 * callbacks only. Main thread only.
 * Since plugin API 1.0.
 */
int32_t zen_run_dialog(zen_plugin* plugin, const char* title, zen_build_fn build, void* user, const char* ok);

/**
 * Closes the dialog that contains `widget`, as if ok (non-zero) or Cancel was clicked.
 * Since plugin API 1.0.
 */
void zen_close_dialog(zen_widget* widget, int32_t ok);

/* --- Building blocks ---------------------------------------------------------------------- */

/**
 * Puts the following building blocks side by side.
 * Since plugin API 1.0.
 */
zen_widget* zen_ui_row(zen_widget* parent);

/**
 * Puts the following building blocks one below the other.
 * Since plugin API 1.0.
 */
zen_widget* zen_ui_column(zen_widget* parent);

/**
 * Puts the following building blocks in rows of `columns`.
 * Since plugin API 1.0.
 */
zen_widget* zen_ui_grid(zen_widget* parent, int32_t columns);

/**
 * A column with a heading.
 * Since plugin API 1.0.
 */
zen_widget* zen_ui_group(zen_widget* parent, const char* title);

/**
 * Tabs; add them with zen_ui_tab.
 * Since plugin API 1.0.
 */
zen_widget* zen_ui_tabs(zen_widget* parent);

/**
 * A tab (a column) of zen_ui_tabs.
 * Since plugin API 1.0.
 */
zen_widget* zen_ui_tab(zen_widget* tabs, const char* title);

/**
 * Text, wrapped to the width.
 * Since plugin API 1.0.
 */
zen_widget* zen_ui_text(zen_widget* parent, const char* text);

/**
 * A button.
 * Since plugin API 1.0.
 */
zen_widget* zen_ui_button(zen_widget* parent, const char* text, zen_widget_fn on_click, void* user);

/**
 * A switch; its value is 0 or 1.
 * Since plugin API 1.0.
 */
zen_widget* zen_ui_toggle(zen_widget* parent, const char* label, int32_t checked, zen_widget_fn on_change, void* user);

/**
 * A slider with a number field.
 * Since plugin API 1.0.
 */
zen_widget* zen_ui_slider(zen_widget* parent, const char* label, double minimum, double maximum, double value, int32_t decimals, zen_slider_style style, zen_widget_fn on_change, void* user);

/**
 * A number field.
 * Since plugin API 1.0.
 */
zen_widget* zen_ui_number(zen_widget* parent, const char* label, double minimum, double maximum, double value, int32_t decimals, zen_widget_fn on_change, void* user);

/**
 * A line of text to edit.
 * Since plugin API 1.0.
 */
zen_widget* zen_ui_text_field(zen_widget* parent, const char* label, const char* text, zen_widget_fn on_change, void* user);

/**
 * A drop-down list; its value is the index.
 * Since plugin API 1.0.
 */
zen_widget* zen_ui_choice(zen_widget* parent, const char* label, const char* const* items, uint32_t count, int32_t index, zen_widget_fn on_change, void* user);

/**
 * A color with the color wheel; non-zero `alpha` also offers transparency.
 * Since plugin API 1.0.
 */
zen_widget* zen_ui_color(zen_widget* parent, const char* label, zen_color color, int32_t alpha, zen_widget_fn on_change, void* user);

/**
 * An angle wheel; its value is in degrees.
 * Since plugin API 1.0.
 */
zen_widget* zen_ui_angle(zen_widget* parent, const char* label, double degrees, zen_widget_fn on_change, void* user);

/**
 * A center field; its point goes from -1 to 1 on both axes.
 * Since plugin API 1.0.
 */
zen_widget* zen_ui_pan(zen_widget* parent, const char* label, double x, double y, zen_widget_fn on_change, void* user);

/**
 * A list; its value is the index of the chosen item, or -1.
 * Since plugin API 1.0.
 */
zen_widget* zen_ui_list(zen_widget* parent, const char* const* items, uint32_t count, int32_t index, zen_widget_fn on_change, void* user);

/**
 * A tree; add items with zen_widget_add_item. Its value is the index of the chosen item, or
 * -1.
 * Since plugin API 1.0.
 */
zen_widget* zen_ui_tree(zen_widget* parent, zen_widget_fn on_change, void* user);

/**
 * Shows an image (copied), scaled down to fit.
 * Since plugin API 1.0.
 */
zen_widget* zen_ui_image(zen_widget* parent, const zen_bitmap* image);

/**
 * A progress bar from 0 to 1.
 * Since plugin API 1.0.
 */
zen_widget* zen_ui_progress(zen_widget* parent, double value);

/**
 * An area the plugin draws on itself.
 * Since plugin API 1.0.
 */
zen_widget* zen_ui_canvas(zen_widget* parent, const zen_canvas_desc* canvas);

/**
 * Value of a toggle, slider, number, choice, angle, list, tree or progress bar.
 * Since plugin API 1.0.
 */
double zen_widget_value(zen_widget* widget);

/**
 * Sets the value (without calling on_change).
 * Since plugin API 1.0.
 */
void zen_widget_set_value(zen_widget* widget, double value);

/**
 * Point of a center field.
 * Since plugin API 1.0.
 */
zen_point zen_widget_point(zen_widget* widget);

/**
 * Sets the point of a center field.
 * Since plugin API 1.0.
 */
void zen_widget_set_point(zen_widget* widget, zen_point point);

/**
 * Color of a color field.
 * Since plugin API 1.0.
 */
zen_color zen_widget_color(zen_widget* widget);

/**
 * Sets the color of a color field.
 * Since plugin API 1.0.
 */
void zen_widget_set_color(zen_widget* widget, zen_color color);

/**
 * Text of a text, button, text field or group; valid until the next call on the same thread.
 * Since plugin API 1.0.
 */
const char* zen_widget_text(zen_widget* widget);

/**
 * Changes that text.
 * Since plugin API 1.0.
 */
void zen_widget_set_text(zen_widget* widget, const char* text);

/**
 * Replaces the items of a choice or list.
 * Since plugin API 1.0.
 */
void zen_widget_set_items(zen_widget* widget, const char* const* items, uint32_t count);

/**
 * Adds an item to a tree below item `parent` (-1 = top level). Returns its index.
 * Since plugin API 1.0.
 */
int32_t zen_widget_add_item(zen_widget* tree, int32_t parent, const char* text);

/**
 * Replaces the image of an image block.
 * Since plugin API 1.0.
 */
void zen_widget_set_image(zen_widget* widget, const zen_bitmap* image);

/**
 * Enables or disables a building block and what it contains.
 * Since plugin API 1.0.
 */
void zen_widget_set_enabled(zen_widget* widget, int32_t enabled);

/**
 * Shows or hides a building block.
 * Since plugin API 1.0.
 */
void zen_widget_set_visible(zen_widget* widget, int32_t visible);

/**
 * Text shown when the pointer rests on it.
 * Since plugin API 1.0.
 */
void zen_widget_set_tooltip(zen_widget* widget, const char* text);

/**
 * A name for automated tests and accessibility tools.
 * Since plugin API 1.0.
 */
void zen_widget_set_name(zen_widget* widget, const char* name);

/**
 * Draws a canvas again.
 * Since plugin API 1.0.
 */
void zen_widget_update(zen_widget* canvas);

/* --- Drawing ------------------------------------------------------------------------------ */

/**
 * A color of the current theme.
 * Since plugin API 1.0.
 */
zen_color zen_theme_color(zen_theme_role role);

/**
 * Size of the canvas in pixels.
 * Since plugin API 1.0.
 */
void zen_draw_size(zen_painter* painter, double* width, double* height);

/**
 * Draws a line.
 * Since plugin API 1.0.
 */
void zen_draw_line(zen_painter* painter, double x0, double y0, double x1, double y1, zen_color color, double width);

/**
 * Draws or fills a rectangle.
 * Since plugin API 1.0.
 */
void zen_draw_rect(zen_painter* painter, double x, double y, double width, double height, zen_color color, int32_t filled);

/**
 * Draws or fills the ellipse in a rectangle.
 * Since plugin API 1.0.
 */
void zen_draw_ellipse(zen_painter* painter, double x, double y, double width, double height, zen_color color, int32_t filled);

/**
 * Draws text in the user interface font; x, y is the top left.
 * Since plugin API 1.0.
 */
void zen_draw_text(zen_painter* painter, double x, double y, const char* text, zen_color color);

/**
 * Draws an image scaled into a rectangle.
 * Since plugin API 1.0.
 */
void zen_draw_bitmap(zen_painter* painter, double x, double y, double width, double height, const zen_bitmap* image);

/* --- Functions the plugin provides ----------------------------------------------------- */

/**
 * Describes the plugin. Called before zen_plugin_init; must not do anything else. Required.
 * Since plugin API 1.0.
 */
ZEN_PLUGIN_EXPORT const zen_plugin_info* zen_plugin_query(void);

/**
 * Starts the plugin. Return 0 on success; any other value stops the plugin and Zenolith shows
 * it as failed. Required.
 * Since plugin API 1.0.
 */
ZEN_PLUGIN_EXPORT int zen_plugin_init(zen_plugin* plugin);

/**
 * Called once before Zenolith exits. Optional.
 * Since plugin API 1.0.
 */
ZEN_PLUGIN_EXPORT void zen_plugin_shutdown(zen_plugin* plugin);

#ifdef __cplusplus
}
#endif

#endif /* ZENOLITH_PLUGIN_H */
