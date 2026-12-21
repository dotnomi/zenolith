<!-- SPDX-License-Identifier: MIT -->
# Hello – a Zenolith plugin

An example and a template for Zenolith plugins: an adjustment (“Warm Tone”) and a command that
counts the layers of the image, with a German translation and an icon.

## Layout of a plugin repository

Zenolith's **Install from Repository…** expects this layout, and the official plugin catalog
lists the releases of repositories like this one:

| Path | What it is |
|---|---|
| `manifest.json` | ID, name, version, API version and library name of the plugin |
| `CMakeLists.txt` | Builds the plugin with `zenolith_add_plugin()` of the SDK |
| `src/` | The source code |
| `translations/<language>.json` | Optional: translations of the texts passed to `zen_tr` |
| `icons/` | Optional: SVG icons of commands, tools and windows |
| `LICENSE` | The license of the plugin (any license is fine) |
| `.github/workflows/release.yml` | Builds a release when a tag `v<version>` is pushed |

## Releasing

1. Set `version` in `manifest.json`, for example `1.1.0`.
2. Push the tag: `git tag v1.1.0 && git push origin v1.1.0`.

The workflow builds the plugin for x86_64 and aarch64, attaches
`<id>-<version>.zenplugin` and `<id>-<version>.zenplugin.sha256` to the release and attests where
the package was built.

To be listed in the [official catalog](https://github.com/dotnomi/zenolith-plugin-catalog), open a
pull request there once. After that, its bot proposes every new release, and the maintainers
approve it before users are offered the update. Without a catalog, users can still type in the
repository (`owner/name`) under **Settings → Plugins → Install from Repository…**; nobody reviews
it then.

## Building locally

```bash
cmake -B build -DZENOLITH_SDK_DIR=/path/to/zenolith/sdk
cmake --build build --target hello_package
ZEN_PLUGIN_PATH=$PWD/build zenolith --new-instance --plugin-dev
```
