# Zenolith plugin SDK

Everything a plugin needs, under the MIT license so that plugins may use any license
(see [PLUGIN-EXCEPTION.md](../PLUGIN-EXCEPTION.md)).

| Path | What it is |
|---|---|
| [`include/zenolith/plugin.h`](include/zenolith/plugin.h) | The C API. What is not declared here is not part of the API. |
| [`api/plugin-api.json`](api/plugin-api.json) | The definition of the API, from which the header is generated. |
| [`API-POLICY.md`](API-POLICY.md) | How the API is versioned, deprecated and removed. |
| [`cmake/ZenolithPlugin.cmake`](cmake/ZenolithPlugin.cmake) | `zenolith_add_plugin()`: builds a plugin and lays out its folder. |
| [`tools/zenplugin.py`](tools/zenplugin.py) | Packs a plugin folder into a `.zenplugin` file and checks one. |
| [`examples/hello/`](examples/hello/) | A small, complete plugin and the template for a plugin repository, with a release workflow. |

Plugins are written in C or in any language that can call and export C functions (C++ with
`extern "C"`, Rust, Zig, …). They don't use Qt: windows, dialogs and settings pages are built from
the building blocks of Zenolith, so they look like the rest of Zenolith in every theme.

`cmake --build <build folder> --target plugin_sdk` in Zenolith's source tree packs this folder into
`zenolith-plugin-sdk-<api>.tar.gz`, for authors who don't want the whole source.

## What plugins can add

| Area | Functions | Notes |
|---|---|---|
| Adjustments and effects | `zen_register_effect`, `zen_properties_add_*`, `zen_values_*` | Dialogs are made from the properties; rendering is split into tiles on several threads |
| File formats | `zen_register_file_type`, `zen_output_write`, `zen_error_set` | Open, Save As and the format's save options |
| Documents and layers | `zen_document_*`, `zen_layer_*`, `zen_document_begin_edit` | Changes become one step in the history |
| Commands | `zen_register_command`, `zen_add_menu_item`, `zen_add_command_bar_button`, `zen_add_title_bar_button` | Menus are paths such as `"Image"` or `"Plugin Tests/More"` |
| Tools | `zen_register_tool`, `zen_tool_*` | Pointer and key events, cursor, overlay, options of the toolbar |
| Windows and dialogs | `zen_register_panel`, `zen_show_panel`, `zen_run_dialog`, `zen_ui_*`, `zen_widget_*` | Rows, columns, grids, groups, tabs, text, buttons, sliders, numbers, choices, colors, angles, lists, trees, images, progress and canvases |
| Drawing | `zen_draw_*`, `zen_theme_color` | On a `zen_ui_canvas`, in the colors of the current theme |
| Settings | `zen_register_settings_page`, `zen_setting_*` | Pages after Zenolith's own; values are stored per plugin |
| Everything else | `zen_subscribe`, `zen_add_status_item`, `zen_show_message`, `zen_tr`, `zen_log` | Events, status bar, messages, translations, the log |

Plugins only **add**: they cannot change or remove what Zenolith itself shows.

## A first plugin

[`examples/hello/hello.c`](examples/hello/hello.c) is a complete plugin. Its core:

```c
#include <zenolith/plugin.h>

static zen_plugin* g_plugin;

ZEN_PLUGIN_EXPORT const zen_plugin_info* zen_plugin_query(void) {
    static const zen_plugin_info info = {
        sizeof(zen_plugin_info), ZEN_PLUGIN_API_MAJOR, ZEN_PLUGIN_API_MINOR,
        "org.example.hello", "Hello", "1.0.0", "Your Name", "MIT",
        "https://example.org/hello", "Shows how a plugin adds a command.",
    };
    return &info;
}

static void say_hello(void* user) {
    (void)user;
    zen_show_message(g_plugin, "Hello", "Hello from my plugin");
}

ZEN_PLUGIN_EXPORT int zen_plugin_init(zen_plugin* plugin) {
    zen_command_desc command = {0};
    g_plugin = plugin;
    command.size = sizeof command;
    command.id = "say-hello";
    command.name = "Say Hello";
    command.run = say_hello;
    if (zen_register_command(plugin, &command) != 0) {
        return 1;
    }
    return zen_add_menu_item(plugin, "say-hello", "Image");
}
```

### Building it

With CMake and the helper of the SDK:

```cmake
cmake_minimum_required(VERSION 3.16)
project(hello C)
include(/path/to/sdk/cmake/ZenolithPlugin.cmake)
zenolith_add_plugin(hello
    SOURCES hello.c
    MANIFEST manifest.json
    TRANSLATIONS translations   # optional
    ICONS icons)                # optional
```

```bash
cmake -B build && cmake --build build && cmake --build build --target hello_package
```

This builds the ready plugin folder `build/<id>/` and packs it into `build/<id>-<version>.zenplugin`.

Without CMake:

```bash
cc -shared -fPIC -fvisibility=hidden -o hello.so hello.c -I/path/to/sdk/include
```

Plugins don't link against anything of Zenolith: the functions of the API come from the running
Zenolith when the plugin is loaded.

## The plugin folder

A plugin is a folder named after its ID:

```
org.example.hello/
├── manifest.json
├── lib/
│   ├── x86_64/hello.so
│   └── aarch64/hello.so
├── translations/        (optional)
│   └── de.json
└── icons/               (optional)
    └── hello.svg
```

```json
{
  "id": "org.example.hello",
  "name": "Hello",
  "version": "1.0.0",
  "api": "1.0",
  "library": "hello.so",
  "author": "Your Name",
  "license": "MIT",
  "homepage": "https://example.org/hello",
  "description": "Shows how a plugin adds a command."
}
```

- `api` is the plugin API version the plugin was built against (`ZEN_PLUGIN_API_MAJOR.MINOR`).
- `lib/` holds one build per processor architecture (`x86_64`, `aarch64`, …); a single
  `hello.so` next to `manifest.json` also works.
- `translations/<language>.json` maps the English text to the translation; `zen_tr` looks it up
  in the language of Zenolith (`de`, `de_AT`, …) and falls back to the English text.
- An icon given as a relative path ending in `.svg` comes from the plugin folder. Draw it with
  `stroke="currentColor"` so that it takes the colors of the theme. Built-in icons are named
  without `.svg` (for example `"plugin"`).

## Installing

**Settings → Plugins** offers three ways, all for the current user and effective at the next start:

- **Install Plugin…** installs a `.zenplugin` file.
- **Install from Repository…** installs the newest release of a GitHub repository, typed in as
  `owner/name` or picked from a catalog. Zenolith always asks first and names the repository.
- **Remove** takes a plugin installed for the user away again (to the trash).

Zenolith also finds plugin folders in:

- `~/.local/share/zenolith/plugins` for the current user
- `<libdir>/zenolith/plugins` (e.g. `/usr/lib/x86_64-linux-gnu/zenolith/plugins`) for all users

A `.zenplugin` file is a zip archive of the plugin folder. `tools/zenplugin.py pack <folder>`
makes one; Zenolith refuses archives with paths outside the folder, links, a missing build for the
computer's architecture, or a newer API than its own.

## Plugin repositories

A plugin that should be installable from its repository follows the layout of
[`examples/hello/`](examples/hello/) (`manifest.json`, `CMakeLists.txt`, `src/`, optional
`translations/` and `icons/`, `LICENSE`) and keeps its
[release workflow](examples/hello/.github/workflows/release.yml). Pushing a tag `v<version>`
that matches the version in `manifest.json` builds the plugin for x86_64 and aarch64, attaches
two files to the GitHub release and attests that the package was built there
([artifact attestation](https://docs.github.com/actions/security-for-github-actions/using-artifact-attestations)):

- `<id>-<version>.zenplugin`
- `<id>-<version>.zenplugin.sha256` (the output of `sha256sum`)

Typed in as `owner/name` under **Install from Repository…**, Zenolith reads the newest release
through the GitHub API, downloads both, installs the package only if the checksum matches, and
writes `source.json` into the plugin folder. With the update check of Zenolith turned on, it
offers newer releases of such plugins in Settings → Plugins. Nobody reviews these: the checksum
protects against broken downloads, not against a repository that was taken over. Catalogs are
the reviewed way.

## Catalogs

A catalog lists plugins with every version it approved. Users pick them in **Install from
Repository…**, and a plugin installed from a catalog is only ever updated to versions that same
catalog lists: a release that nobody approved, for example from a stolen account, reaches no one.

**The official catalog** is
[github.com/dotnomi/zenolith-plugin-catalog](https://github.com/dotnomi/zenolith-plugin-catalog).
Zenolith uses it from the start (users can turn it off). To be listed, open a pull request there;
its README explains the review. Plugins whose source code is not public can be listed too: the
maintainers then review the packages themselves, and Zenolith tells users that the source code is
not public.

**Other catalogs** can be added by users, as `owner/name` (the `catalog.json` that repository
publishes on GitHub Pages, `https://owner.github.io/name/catalog.json`) or as any https address.
Forking the official catalog's repository gives the same checks and update bot.

A catalog is one file, `catalog.json`:

```json
{
  "format": 1,
  "name": "My Plugins",
  "plugins": [
    {
      "id": "org.example.hello",
      "name": "Hello",
      "description": "Shows how a plugin adds an adjustment and a command.",
      "author": "Example Author",
      "license": "MIT",
      "homepage": "https://example.org/hello",
      "repository": "example/hello",
      "source": "open",
      "versions": [
        {
          "version": "1.0.0",
          "api": "1.0",
          "architectures": ["x86_64", "aarch64"],
          "url": "https://github.com/example/hello/releases/download/v1.0.0/org.example.hello-1.0.0.zenplugin",
          "sha256": "…"
        }
      ]
    }
  ],
  "blocked": [
    { "id": "org.example.bad", "version": "2.0.1", "reason": "Sends files away." },
    { "sha256": "…", "reason": "A damaged package." }
  ]
}
```

- `id`, `name` and at least one version with `version`, `api`, `architectures`, an https `url`
  and its `sha256` are required. `zenplugin.py check --json <file>` prints these facts of a
  package. Zenolith installs the newest version that runs on the computer and checks that the
  package has that ID, version and checksum.
- `source` is `open` or `closed` (the source code is not public).
- `blocked` withdraws versions: by `id` (every version, or the one `version`) or by the `sha256`
  of a package. Zenolith stops loading them from its next start and tells the user once. A catalog
  only withdraws plugins installed from it; the official catalog withdraws any.

## Rules

- **Register during `zen_plugin_init` only.** Effects, formats, commands, tools, panels and
  settings pages can't be added later; `zen_subscribe` can.
- **Descriptions start with `size`.** Set it to `sizeof` the struct; Zenolith reads only what a
  plugin's version of the struct contains, so old plugins keep working when fields are added.
- **Threads.** `render` of an effect runs on several threads at once, each for its own tiles: use
  only its arguments. Everything else is called on the main thread, and the functions that say
  "Main thread only" may only be called from there.
- **Strings** Zenolith hands over are valid until the callback returns; copy what you keep.
  Strings a plugin hands over are copied by Zenolith.
- **Documents.** A plugin may change documents it created. To change an open image, wrap the
  changes in `zen_document_begin_edit` and `zen_document_end_edit`: they become one step in the
  history, and `keep = 0` takes them back.
- Wrong use (a missing callback, a handle that doesn't exist, registering after start) is refused
  and written to the log with the name of the function.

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
| `ZEN_PLUGIN_PATH=dir1:dir2` | Searches only these folders (for example the build folder of a plugin) |

If Zenolith crashes while a plugin is running, it turns that plugin off at the next start and says
so in Settings → Plugins, where it can be turned on again.
