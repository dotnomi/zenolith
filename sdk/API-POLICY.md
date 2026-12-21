# Plugin API policy

How the plugin API of Zenolith changes, so that plugins keep working and their authors know early
what they have to change.

## One definition

[`api/plugin-api.json`](api/plugin-api.json) is the only definition of the API. Everything else is
generated from it by [`tools/scripts/plugin_api.py`](../tools/scripts/plugin_api.py):

- the header [`include/zenolith/plugin.h`](include/zenolith/plugin.h)
- the exported functions of `libzenolith-plugin.so.<major>` (symbol version `ZENOLITH_PLUGIN_<major>`)
- the list of deprecated and removed parts that Zenolith checks plugins against

What is not in this file is not part of the API, even if a plugin can reach it. Functions whose
names start with `zen_internal_` are internal: plugins that use them are not loaded.

## Versions

The API has its own version `major.minor`, independent of Zenolith's version.

| Change | Version |
|---|---|
| New function, type, constant, or a new field at the end of a struct | minor + 1 |
| Removing or changing anything | major + 1, and only after the deprecation period |

A plugin built against API `M.m` loads in every Zenolith with API `M.n` where `n ≥ m`. A plugin
for another major version does not load.

Every part of the API says since which version it exists (`since`). Structs that may grow start
with a `size` field, so that Zenolith knows which fields a plugin knows.

## Deprecation

Nothing is removed without warning. Before a part of the API may be removed:

1. It is marked as deprecated in `plugin-api.json`, with
   - `api`: the API version that deprecates it
   - `release`: the Zenolith release that deprecates it
   - `removed_after_releases`: after how many stable releases it may be removed; **at least 1**
   - `replacement`: what to use instead, if anything
   - `reason`: why
2. From then on:
   - the header marks it with `ZEN_DEPRECATED("…; removed N stable releases after …")`, so the
     compiler warns
   - Settings → Plugins shows each plugin that uses it, with the replacement and the number of
     stable releases left
   - a call writes a warning to the log, naming the plugin (with `--plugin-dev`, every call)
3. It still works as before during the whole period.
4. Only when at least `removed_after_releases` stable releases have been published since `release`
   may it be removed, and only together with a new major version. Its name then moves to
   `removed` with the replacement, so that Zenolith can tell users which plugin needs an update
   and why.

Stable releases are counted from the release folders in [`changelog/`](../changelog/). Nightly
builds don't count.

## Checks

CI runs `plugin_api.py check` on every change. It fails if:

- the definition is incomplete (no `since`, no `doc`, a deprecation without its fields, a
  `removed_after_releases` below 1)
- the committed header doesn't match the definition
- compared with the definition of the last release: something was removed or changed without a new
  major version, removed before its deprecation period ended, or added without a new minor
  version
