# Zenolith plugin SDK

Everything a plugin needs, under the MIT license so that plugins may use any license
(see [PLUGIN-EXCEPTION.md](../PLUGIN-EXCEPTION.md)).

| Path | What it is |
|---|---|
| [`include/zenolith/plugin.h`](include/zenolith/plugin.h) | The C API. What is not declared here is not part of the API. |
| [`api/plugin-api.json`](api/plugin-api.json) | The definition of the API, from which the header is generated. |
| [`API-POLICY.md`](API-POLICY.md) | How the API is versioned, deprecated and removed. |

> [!NOTE]
> Plugin API 1.0 can load and start plugins and lets them log. Effects, file formats, tools,
> commands and panels follow in the next versions of the API.

## A minimal plugin

```c
#include <zenolith/plugin.h>

const zen_plugin_info* zen_plugin_query(void) {
    static const zen_plugin_info info = {
        sizeof(zen_plugin_info), ZEN_PLUGIN_API_MAJOR, ZEN_PLUGIN_API_MINOR,
        "org.example.hello", "Hello", "1.0.0", "Your Name", "MIT",
        "https://example.org/hello", "Says hello in the log.",
    };
    return &info;
}

int zen_plugin_init(zen_plugin* plugin) {
    zen_log(plugin, ZEN_LOG_INFO, "Hello from my plugin");
    return 0;
}
```

```bash
cc -shared -fPIC -o hello.so hello.c -I/path/to/zenolith/sdk/include -lzenolith-plugin
```

Plugins are written in C or in any language that can call and export C functions (C++ with
`extern "C"`, Rust, Zig, …). They don't use Qt: user interfaces will be built from the building
blocks of Zenolith.

## Installing

Zenolith looks for plugins in:

- `~/.local/share/zenolith/plugins` for the current user
- `<libdir>/zenolith/plugins` (e.g. `/usr/lib/x86_64-linux-gnu/zenolith/plugins`) for all users

A plugin is a folder named after its ID:

```
org.example.hello/
├── manifest.json
└── lib/
    ├── x86_64/plugin.so
    └── aarch64/plugin.so
```

```json
{
  "id": "org.example.hello",
  "name": "Hello",
  "version": "1.0.0",
  "api": "1.0",
  "library": "plugin.so"
}
```

`api` is the plugin API version the plugin was built against (`ZEN_PLUGIN_API_MAJOR.MINOR`).
While developing, a single `hello.so` directly in the plugins folder also works.

## Checks before loading

Before Zenolith loads a plugin, it reads which functions the library imports:

- A function that was **removed** from the API, or one that is internal to Zenolith, keeps the
  plugin from loading. The settings say which function and what replaces it.
- A **deprecated** function is listed under the plugin in Settings → Plugins, with its replacement
  and how many stable releases are left before it may be removed. Using it also writes a warning
  to the log once per start (with `--plugin-dev`, on every call).
- A plugin built for a newer API (a higher minor version) or another major version is shown as
  incompatible.

The compiler warns about deprecated functions as well: they carry `ZEN_DEPRECATED("…")`.

## Developing

| Option | Effect |
|---|---|
| `zenolith --plugin-dev` | Shows `ZEN_LOG_DEBUG` messages and every call of a deprecated function |
| `zenolith --no-plugins` | Starts without loading any plugin |
| `ZEN_PLUGIN_PATH=dir1:dir2` | Searches only these folders |

If Zenolith crashes while a plugin is running, it turns that plugin off at the next start and says
so in Settings → Plugins, where it can be turned on again.
