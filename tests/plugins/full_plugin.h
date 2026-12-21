/* SPDX-License-Identifier: GPL-3.0-or-later */
/* What the full test plugin saw, for the tests (not part of the plugin API). */
#ifndef FULL_PLUGIN_H
#define FULL_PLUGIN_H

#include <stdint.h>
#include <zenolith/plugin.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct full_plugin_state {
    int started;
    int stopped;
    int prepared;
    int released;
    int32_t env_width;
    int loaded;
    int saved;
    int saved_option;
    zen_color saved_corner;
    int runs;
    char greeting[32];
    char language[8];
    char translated[64];
    int write_outside_edit;
    int begin_twice;
    int stamped;
    int open_result;
    zen_color primary;
    zen_color secondary;
    int hello;
    int toggled;
    int toggle_enabled;
    int events[9];
    char event_text[512];
    int tool_activated;
    int tool_deactivated;
    int tool_down;
    int tool_move;
    int tool_up;
    int tool_commit;
    int tool_cancel;
    int tool_button;
    int tool_modifiers;
    int tool_width;
    double tool_scale;
    double tool_x;
    double tool_y;
    char tool_text[16];
    int changes;
    char last_change[16];
    double last_value;
    char last_text[64];
    zen_color last_color;
    zen_point last_point;
    int refreshed;
    int panel_built;
    int bad_parent;
    int drawn;
    int canvas_width;
    int canvas_down;
    int canvas_up;
    double canvas_x;
    double canvas_y;
    char canvas_text[16];
    int dialog_result;
    double dialog_value;
    double after_close;
    int settings_built;
} full_plugin_state;

/* Exported by full.so; the tests find it with dlsym. */
__attribute__((visibility("default"))) full_plugin_state* full_plugin_state_get(void);

#ifdef __cplusplus
}
#endif

#endif
