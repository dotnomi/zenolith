<div align="center">

# Contributing to Zenolith

Thank you for your interest! Bug reports, ideas and translations are very welcome.
For code changes, please open an issue first and wait for a go-ahead.

[Report a bug](https://github.com/dotnomi/zenolith/issues) · [Suggest an idea](https://github.com/dotnomi/zenolith/issues) · [Roadmap](https://github.com/dotnomi/zenolith/wiki/Roadmap) · [README](README.md)

</div>

## Contents

- [Ways to help](#ways-to-help)
- [Your own work only](#your-own-work-only)
- [Building and testing](#building-and-testing)
- [Reading crash reports](#reading-crash-reports)
- [Pull requests](#pull-requests)
- [Code style](#code-style)
- [Translations](#translations)
- [Plugin API](#plugin-api)
- [Code of conduct](#code-of-conduct)

## Ways to help

| You want to | Do this |
|---|---|
| Report a bug | Open an [issue](https://github.com/dotnomi/zenolith/issues) with your version, distribution and the steps to reproduce it |
| Suggest an idea | Open an [issue](https://github.com/dotnomi/zenolith/issues) and describe what you want to do with it |
| Translate | Open an issue for your language, then send the `.ts` file (see [Translations](#translations)) |
| Change code | Open an issue first, so that nobody does work that does not fit the project |

## Your own work only

Only contribute your own work. Please don't submit code, artwork or text taken from other software,
and don't use decompiled or disassembled proprietary programs as a reference. Algorithms from
textbooks, papers or open source projects under a compatible license are fine; name the source in a
comment.

> [!NOTE]
> AI tools are welcome. Zenolith itself is built with generative AI (see the
> [disclaimer](README.md#disclaimer)). The same rules apply as for code you type yourself: you have
> read and understood every line, you have tested the change, and you are responsible for it.
> Please mention in the pull request what you used AI for.

Every commit is signed off with `git commit -s` ([Developer Certificate of Origin](https://developercertificate.org/)).
With it you confirm that you may contribute the change under the project's license.

## Building and testing

```bash
cmake --preset dev && cmake --build --preset dev
```

```bash
ctest --preset dev
```

Before a pull request, also run the sanitizer build (`asan` preset) and make sure the code is
formatted with `clang-format`. CI builds with GCC and Clang (`-Werror`) and runs all tests.

## Reading crash reports

A crash report lists the stack as addresses. Every release and nightly build has its debug symbols
as `Zenolith-…-debug-symbols.tar.xz`, and the report names the build it came from. This turns the
stack into functions, files and lines (it downloads the matching symbols; needs `addr2line` from
binutils):

```bash
tools/scripts/symbolize.py zenolith-crash-2026-12-20-043528.zip
```

For your own builds, collect the symbols first and pass them with `--symbols`:

```bash
tools/scripts/debug-symbols.sh build/symbols build/dev/src/app/zenolith
```

## Pull requests

1. Branch from `main`, e.g. `brush-hardness` or `gradient-dither-fix`.
2. Keep pull requests small and focused. For UI changes, attach screenshots in the light and dark
   theme.
3. Write commit messages in English. The first line is a short sentence in the imperative mood
   ("Add …", "Fix …", "Keep …"), without a type prefix and without a full stop. After a blank
   line, explain what changed and why, if that is not obvious:

   ```
   Add a hardness option to the paintbrush

   Hardness 0–100 %, default 75 %. Edge falloff with smoothstep.

   Signed-off-by: Your Name <you@example.org>
   ```

4. Every user-visible change gets a small file in `changelog/unreleased/` in the same commit
   (format: [changelog/README.md](changelog/README.md)). It feeds **Help → What's New** and the
   release pages.

## Code style

<details><summary>Rules for C++ code, files and icons</summary>

- **C++20**, formatted with `clang-format` (configuration in the repository: LLVM based, 4 spaces,
  120 columns).
- Everything in the repository is English: identifiers, comments, commit messages.
- Names: `PascalCase` for types, `camelCase` for functions and variables, `m_` for members,
  `kConstant` for constants, namespaces `zen::<module>`.
- No raw `new`/`delete`; use `std::unique_ptr`/`std::shared_ptr` and `std::span` instead of
  pointer plus length.
- The core modules (`core`, `effects`, `io`) do not depend on Qt Widgets.
- No color or size values in UI code: use the design tokens from `src/ui/tokens.json`.
<!-- REUSE-IgnoreStart -->
- Every file starts with `// SPDX-License-Identifier: GPL-3.0-or-later` (or the comment syntax
  of its language).
<!-- REUSE-IgnoreEnd -->
- New functionality comes with tests; for pixel results, compare against reference images.
- New icons are SVGs on a 16 px grid with monochrome 1.5 px lines and `currentColor`, licensed
  under CC BY-SA 4.0.

</details>

## Translations

The UI texts are English in the code. Translations live in `i18n/zenolith_<language>.ts` and can be
edited with Qt Linguist or any text editor. To improve the German translation or add a new
language, please open an issue first; then send a pull request with the `.ts` file.

<details><summary>For developers</summary>

- Write visible texts in English and translate them with `tx("…")` (`zen/ui/Translate.h`) in the
  UI, or `zen::core::tr("…")` in the Qt-free core. Texts in tables (tools, effects, options) are
  translated with `tx()` when shown. Never translate user data such as renamed layers.
- If one English text needs different translations in different places, pass a context:
  `tx("Overlay", "blend mode")`. The translation file then has an entry with that `<comment>`.
- `python3 tools/scripts/update_translations.py` collects new texts into `i18n/*.ts`; `--check`
  lists untranslated texts (test `translations_complete`).
- `ZEN_LANGUAGE=de` starts with a language regardless of the settings, `ZEN_TR_MISSING=1` reports
  texts without a translation at runtime.

</details>

## Plugin API

The plugin API is defined in [`sdk/api/plugin-api.json`](sdk/api/plugin-api.json); the header and
the exported functions are generated from it. Changes follow the
[plugin API policy](sdk/API-POLICY.md): additions raise the minor version, and nothing is removed
before it has been deprecated for at least one stable release. After changing the definition,
regenerate the header:

```bash
python3 tools/scripts/plugin_api.py header > sdk/include/zenolith/plugin.h
```

`ctest` checks both, and compares the API with the last release. A new function is covered by
[`tests/plugins/full_plugin.c`](tests/plugins/full_plugin.c), the plugin that uses every part of
the API, and by a test in `tst_plugins` or `tst_ui` that checks what the plugin observed. The
example in [`sdk/examples/hello/`](sdk/examples/hello/) is built with the SDK's CMake helper,
packed, installed and loaded by the tests as well; `--target plugin_sdk` packs the SDK on its own.

Code under `sdk/` is MIT-licensed, so that plugins under any license can use it
([PLUGIN-EXCEPTION.md](PLUGIN-EXCEPTION.md)). By contributing to it, you agree to that license.

## Code of conduct

We follow the [Contributor Covenant 2.1](https://www.contributor-covenant.org/version/2/1/code_of_conduct/).
