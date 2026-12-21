/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Plugins for tst_plugins, one source with a variant per define:
 *   TEST_GOOD      starts, logs, writes "started" and (at shutdown) "stopped" into its folder
 *   TEST_FAILING   zen_plugin_init returns 7
 *   TEST_NO_QUERY  lacks zen_plugin_query
 *   TEST_NEWER     needs plugin API 1.99
 *   TEST_INTERNAL  uses zen_internal_set_host
 *   TEST_UNKNOWN   uses a function Zenolith does not have
 *   TEST_CRASH     crashes in zen_plugin_init (segmentation fault) */
#include <zenolith/plugin.h>

#include <stdio.h>
#include <string.h>

#ifndef TEST_ID
#define TEST_ID "org.zenolith.test.good"
#endif

static void touch(zen_plugin* plugin, const char* name) {
    char path[4096];
    snprintf(path, sizeof path, "%s/%s", zen_plugin_directory(plugin), name);
    FILE* f = fopen(path, "w");
    if (f) {
        uint32_t major = 0, minor = 0;
        zen_api_version(&major, &minor);
        fprintf(f, "%u.%u %s\n", (unsigned)major, (unsigned)minor, zen_host_version());
        fclose(f);
    }
}

#ifndef TEST_NO_QUERY
const zen_plugin_info* zen_plugin_query(void) {
    static const zen_plugin_info info = {
        sizeof(zen_plugin_info),
        ZEN_PLUGIN_API_MAJOR,
#ifdef TEST_NEWER
        99,
#else
        ZEN_PLUGIN_API_MINOR,
#endif
        TEST_ID,
        "Test Plugin",
        "1.2.3",
        "Zenolith contributors",
        "GPL-3.0-or-later",
        "https://example.org/plugin",
        "A plugin for the tests.",
    };
    return &info;
}
#endif

#ifdef TEST_INTERNAL
struct zen_host_table;
void zen_internal_set_host(const struct zen_host_table* host);
#endif
#ifdef TEST_UNKNOWN
void zen_function_from_the_future(void);
#endif

int zen_plugin_init(zen_plugin* plugin) {
#ifdef TEST_INTERNAL
    zen_internal_set_host(NULL);
#endif
#ifdef TEST_UNKNOWN
    zen_function_from_the_future();
#endif
#ifdef TEST_CRASH
    zen_log(plugin, ZEN_LOG_INFO, "crashing on purpose");
    *(volatile int*)0 = 1;
#endif
#ifdef TEST_FAILING
    (void)plugin;
    return 7;
#else
    zen_log(plugin, ZEN_LOG_INFO, "hello from the test plugin");
    touch(plugin, "started");
    return 0;
#endif
}

void zen_plugin_shutdown(zen_plugin* plugin) { touch(plugin, "stopped"); }
