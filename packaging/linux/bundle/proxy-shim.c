// SPDX-License-Identifier: GPL-3.0-or-later
// libproxy.so.1 for the bundled builds (AppImage, portable). Qt Network links libproxy to find the
// proxy of the desktop; the real library pulls in curl, GnuTLS, libssh, LDAP, Kerberos, a
// JavaScript engine and more, which would all have to be bundled and could not get security
// updates from the system. This replacement keeps only the three functions Qt calls:
//   - if the system has libproxy, every call goes to it (desktop proxy settings, PAC files);
//   - otherwise the usual environment variables apply (http_proxy, https_proxy, all_proxy,
//     no_proxy, also in capitals), and without them the connection is direct.
// Built by stage-qt-app.sh; exports the symbol version of libproxy 0.4.16 and newer.
#define _GNU_SOURCE
#include <ctype.h>
#include <dlfcn.h>
#include <stdlib.h>
#include <string.h>

typedef struct pxProxyFactory_ pxProxyFactory;

typedef void* (*NewFn)(void);
typedef char** (*GetFn)(void*, const char*);
typedef void (*FreeFn)(void*);

struct pxProxyFactory_ {
    void* system; // factory of the system's libproxy, or NULL
};

static void* g_library;
static NewFn g_new;
static GetFn g_get;
static FreeFn g_free;

pxProxyFactory* px_proxy_factory_new(void);

static const char* const kSystemLibproxy[] = {
    "/usr/lib/x86_64-linux-gnu/libproxy.so.1", "/usr/lib/aarch64-linux-gnu/libproxy.so.1",
    "/usr/lib64/libproxy.so.1", "/usr/lib/libproxy.so.1", "/lib/x86_64-linux-gnu/libproxy.so.1",
    "/lib/aarch64-linux-gnu/libproxy.so.1", "/lib64/libproxy.so.1"};

/// Loads the system's libproxy once. RTLD_DEEPBIND: its own calls must not end up in this file,
/// which carries the same names.
static void loadSystem(void) {
    static int done;
    if (done) {
        return;
    }
    done = 1;
    for (size_t i = 0; i < sizeof kSystemLibproxy / sizeof *kSystemLibproxy; ++i) {
        void* library = dlopen(kSystemLibproxy[i], RTLD_NOW | RTLD_LOCAL | RTLD_DEEPBIND);
        if (library == NULL) {
            continue;
        }
        NewFn fnNew = (NewFn)dlsym(library, "px_proxy_factory_new");
        GetFn fnGet = (GetFn)dlsym(library, "px_proxy_factory_get_proxies");
        FreeFn fnFree = (FreeFn)dlsym(library, "px_proxy_factory_free");
        // Never forward to this file itself, should the loader hand it out again.
        if (fnNew != NULL && fnGet != NULL && fnFree != NULL && (void*)fnNew != (void*)px_proxy_factory_new) {
            g_library = library;
            g_new = fnNew;
            g_get = fnGet;
            g_free = fnFree;
            return;
        }
        dlclose(library);
    }
}

static const char* env(const char* lower, const char* upper) {
    const char* value = getenv(lower);
    if (value == NULL || *value == '\0') {
        value = getenv(upper);
    }
    return value != NULL && *value != '\0' ? value : NULL;
}

/// Host of a URL ("scheme://user@host:port/path" → "host"), written to out.
static void hostOf(const char* url, char* out, size_t size) {
    const char* start = strstr(url, "://");
    start = start != NULL ? start + 3 : url;
    const char* at = strpbrk(start, "@/");
    if (at != NULL && *at == '@') {
        start = at + 1;
    }
    size_t length = 0;
    if (*start == '[') { // IPv6
        const char* close = strchr(start, ']');
        length = close != NULL ? (size_t)(close - start + 1) : strlen(start);
    } else {
        length = strcspn(start, ":/?#");
    }
    if (length >= size) {
        length = size - 1;
    }
    for (size_t i = 0; i < length; ++i) {
        out[i] = (char)tolower((unsigned char)start[i]);
    }
    out[length] = '\0';
}

/// no_proxy: comma-separated host names or domain suffixes, "*" for all.
static int bypassed(const char* host) {
    const char* list = env("no_proxy", "NO_PROXY");
    if (list == NULL) {
        return 0;
    }
    const size_t hostLength = strlen(host);
    while (*list != '\0') {
        while (*list == ',' || *list == ' ') {
            ++list;
        }
        size_t length = strcspn(list, ", ");
        const char* entry = list;
        list += length;
        if (length == 0) {
            continue;
        }
        if (length == 1 && *entry == '*') {
            return 1;
        }
        if (*entry == '.') { // ".example.com" matches example.com and its subdomains
            ++entry;
            --length;
        }
        if (hostLength == length && strncasecmp(host, entry, length) == 0) {
            return 1;
        }
        if (hostLength > length && host[hostLength - length - 1] == '.' &&
            strncasecmp(host + hostLength - length, entry, length) == 0) {
            return 1;
        }
    }
    return 0;
}

static char** fromEnvironment(const char* url) {
    char host[256];
    hostOf(url, host, sizeof host);
    const char* proxy = NULL;
    if (!bypassed(host)) {
        if (strncasecmp(url, "https:", 6) == 0) {
            proxy = env("https_proxy", "HTTPS_PROXY");
        } else if (strncasecmp(url, "http:", 5) == 0) {
            proxy = env("http_proxy", "HTTP_PROXY");
        }
        if (proxy == NULL) {
            proxy = env("all_proxy", "ALL_PROXY");
        }
    }
    char** result = calloc(2, sizeof *result);
    if (result == NULL) {
        return NULL;
    }
    // Without a scheme libproxy reports http://
    if (proxy != NULL && strstr(proxy, "://") == NULL) {
        result[0] = malloc(strlen(proxy) + 8);
        if (result[0] != NULL) {
            strcpy(result[0], "http://");
            strcat(result[0], proxy);
        }
    } else {
        result[0] = strdup(proxy != NULL ? proxy : "direct://");
    }
    if (result[0] == NULL) {
        free(result);
        return NULL;
    }
    return result;
}

pxProxyFactory* px_proxy_factory_new(void) {
    loadSystem();
    pxProxyFactory* factory = calloc(1, sizeof *factory);
    if (factory != NULL && g_new != NULL) {
        factory->system = g_new();
    }
    return factory;
}

char** px_proxy_factory_get_proxies(pxProxyFactory* factory, const char* url) {
    if (factory == NULL || url == NULL) {
        return NULL;
    }
    if (factory->system != NULL) {
        return g_get(factory->system, url);
    }
    return fromEnvironment(url);
}

void px_proxy_factory_free(pxProxyFactory* factory) {
    if (factory == NULL) {
        return;
    }
    if (factory->system != NULL) {
        g_free(factory->system);
    }
    free(factory);
}
