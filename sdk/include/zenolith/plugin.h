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

/* --- Functions of Zenolith ------------------------------------------------------------ */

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
