#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""The plugin API of Zenolith, generated from its one definition: sdk/api/plugin-api.json.

    plugin_api.py header                       print sdk/include/zenolith/plugin.h
    plugin_api.py generate <dir>               write the host side into <dir>: exports.c, exports.map,
                                               host_table.h, api_data.cpp
    plugin_api.py check [--baseline <json> | --last-release]
                                               the definition follows the rules, the committed header
                                               is up to date, and compared with a baseline (a file, or
                                               the definition at the newest release tag v*) nothing
                                               was broken or removed early

Rules (sdk/API-POLICY.md): new things raise the minor version; removing or changing something
needs a new major version, and it must have been deprecated for at least as many stable releases
as its deprecation says (at least one). Releases are the folders changelog/<version>/.
"""
import argparse
import json
import re
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
API_FILE = ROOT / "sdk" / "api" / "plugin-api.json"
HEADER_FILE = ROOT / "sdk" / "include" / "zenolith" / "plugin.h"
CHANGELOG = ROOT / "changelog"
NAME = re.compile(r"^(zen_|ZEN_)[A-Za-z0-9_]+$")
VERSION = re.compile(r"^\d+\.\d+$")
RELEASE = re.compile(r"^\d+\.\d+\.\d+$")


def load(path=API_FILE):
    with open(path, encoding="utf-8") as f:
        return json.load(f)


def release_key(version):
    return tuple(int(part) for part in version.split("."))


def releases():
    """Stable releases so far (changelog/<version>/), oldest first."""
    found = [p.name for p in CHANGELOG.iterdir() if p.is_dir() and RELEASE.match(p.name)] if CHANGELOG.is_dir() else []
    return sorted(found, key=release_key)


def releases_since(release):
    """Number of stable releases after `release` (the one that deprecated something)."""
    return sum(1 for r in releases() if release_key(r) > release_key(release))


def items(api):
    """Every named part of the API: (kind, name, entry)."""
    for t in api["types"]:
        yield "type", t["name"], t
        for v in t.get("values", []):
            yield "constant", v["name"], {**v, "since": v.get("since", t["since"]), "deprecated": v.get("deprecated")}
    for f in api["host_functions"]:
        yield "host_function", f["name"], f
    for f in api["plugin_functions"]:
        yield "plugin_function", f["name"], f


# --- Validation -----------------------------------------------------------------------------------

def validate(api):
    errors = []
    version = f"{api['major']}.{api['minor']}"
    seen = set()
    for kind, name, entry in items(api):
        where = f"{kind} {name}"
        if not NAME.match(name):
            errors.append(f"{where}: names start with zen_ or ZEN_")
        if name in seen:
            errors.append(f"{where}: defined twice")
        seen.add(name)
        since = entry.get("since", "")
        if not VERSION.match(since):
            errors.append(f"{where}: 'since' must be an API version like \"1.0\"")
        elif release_key(since) > release_key(version) or int(since.split(".")[0]) > api["major"]:
            errors.append(f"{where}: 'since' {since} is newer than the API version {version}")
        if kind != "constant" and not entry.get("doc"):
            errors.append(f"{where}: needs 'doc'")
        dep = entry.get("deprecated")
        if dep:
            for key in ("api", "release", "removed_after_releases", "reason"):
                if key not in dep:
                    errors.append(f"{where}: deprecation needs '{key}'")
            if "release" in dep and not RELEASE.match(str(dep["release"])):
                errors.append(f"{where}: deprecation 'release' must be a Zenolith release like \"2027.3.412\"")
            if int(dep.get("removed_after_releases", 0)) < 1:
                errors.append(f"{where}: 'removed_after_releases' must be at least 1 (sdk/API-POLICY.md)")
            if dep.get("replacement") and dep["replacement"] not in seen | {n for _, n, _ in items(api)}:
                errors.append(f"{where}: replacement {dep['replacement']} is not part of the API")
    for gone in api.get("removed", []):
        for key in ("name", "kind", "removed_in", "reason"):
            if key not in gone:
                errors.append(f"removed {gone.get('name', '?')}: needs '{key}'")
        if gone.get("name") in seen:
            errors.append(f"removed {gone['name']}: still part of the API")
    return errors


def signature(kind, entry):
    """What must not change within a major version."""
    if kind in ("host_function", "plugin_function"):
        return (entry["returns"], tuple(p["type"] for p in entry["params"]), entry.get("required", False))
    if kind == "constant":
        return entry["value"]
    if entry["kind"] == "struct":
        return ("struct", tuple((f["name"], f["type"]) for f in entry["fields"]))
    if entry["kind"] == "callback":
        return ("callback", entry["returns"], tuple(p["type"] for p in entry["params"]))
    return (entry["kind"],)


def compatibility(old, new):
    errors = []
    old_items = {name: (kind, entry) for kind, name, entry in items(old)}
    new_items = {name: (kind, entry) for kind, name, entry in items(new)}
    tombstones = {g["name"]: g for g in new.get("removed", [])}
    same_major = new["major"] == old["major"]
    if new["major"] < old["major"] or (same_major and new["minor"] < old["minor"]):
        errors.append(f"API version went back from {old['major']}.{old['minor']} to {new['major']}.{new['minor']}")
    if new["major"] > old["major"] + 1:
        errors.append("the major version may only go up by one")

    for name, (kind, entry) in old_items.items():
        dep = entry.get("deprecated")
        matured = bool(dep) and releases_since(dep["release"]) >= int(dep["removed_after_releases"])
        if name not in new_items:
            if same_major:
                errors.append(f"{name} was removed without a new major version")
            elif not dep:
                errors.append(f"{name} was removed without being deprecated first")
            elif not matured:
                left = int(dep["removed_after_releases"]) - releases_since(dep["release"])
                errors.append(f"{name} was removed too early: {left} more stable release(s) must pass")
            elif name not in tombstones:
                errors.append(f"{name} was removed: add it to 'removed' with its replacement")
            continue
        new_kind, new_entry = new_items[name]
        old_sig, new_sig = signature(kind, entry), signature(new_kind, new_entry)
        if old_sig == new_sig:
            continue
        if kind == "type" and entry["kind"] == "struct" and new_entry.get("kind") == "struct":
            old_fields, new_fields = old_sig[1], new_sig[1]
            if new_fields[: len(old_fields)] == old_fields:
                for f in new_entry["fields"][len(old_fields):]:
                    if not VERSION.match(f.get("since", "")):
                        errors.append(f"{name}.{f['name']}: a field added later needs 'since'")
                continue  # fields only added at the end
        if same_major or not (dep and matured):
            errors.append(f"{name} changed incompatibly ({old_sig} → {new_sig}); only possible with a new major version after its deprecation period")

    added = [n for n in new_items if n not in old_items]
    if added and same_major and new["minor"] == old["minor"]:
        errors.append(f"new parts {', '.join(added)} need a new minor version")
    for name in added:
        since = new_items[name][1].get("since")
        if since != f"{new['major']}.{new['minor']}":
            errors.append(f"{name} is new: its 'since' must be {new['major']}.{new['minor']}")
    return errors


# --- C header -------------------------------------------------------------------------------------

def wrap_doc(text, indent=""):
    words, lines, line = text.split(), [], ""
    for w in words:
        if len(line) + len(w) + 1 > 92 - len(indent):
            lines.append(line)
            line = w
        else:
            line = f"{line} {w}".strip()
    if line:
        lines.append(line)
    return lines


def comment(text, since, dep, indent=""):
    lines = wrap_doc(text, indent)
    lines.append(f"Since plugin API {since}.")
    if dep:
        lines += wrap_doc(deprecation_text(dep), indent)
    out = [f"{indent}/**"] + [f"{indent} * {line}" for line in lines] + [f"{indent} */"]
    return "\n".join(out)


def deprecation_text(dep):
    text = f"Deprecated since plugin API {dep['api']} (Zenolith {dep['release']}): {dep['reason']}"
    if dep.get("replacement"):
        text += f" Use {dep['replacement']} instead."
    n = int(dep["removed_after_releases"])
    text += f" Removed {n} stable release{'s' if n != 1 else ''} after Zenolith {dep['release']} at the earliest."
    return text


def section(title):
    line = f"/* --- {title} "
    return line + "-" * max(3, 93 - len(line)) + " */"


def c_string(text):
    return json.dumps(text, ensure_ascii=False)


def params(entry):
    return ", ".join(f"{p['type']} {p['name']}" for p in entry["params"]) or "void"


# REUSE-IgnoreStart (license lines of the generated files)
def header(api):
    out = [
        "/* SPDX-License-Identifier: MIT */",
        "/* Generated from sdk/api/plugin-api.json by tools/scripts/plugin_api.py - do not edit. */",
        "/*",
        " * The plugin API of Zenolith. This header is the complete API: what is not declared here is",
        " * not part of it. It is MIT-licensed so that plugins under any license can include it; see",
        " * PLUGIN-EXCEPTION.md for how plugins may be combined with Zenolith, and sdk/API-POLICY.md",
        " * for how the API changes. Build plugins with -lzenolith-plugin.",
        " */",
        "#ifndef ZENOLITH_PLUGIN_H",
        "#define ZENOLITH_PLUGIN_H",
        "",
        "#include <stddef.h>",
        "#include <stdint.h>",
        "",
        "#ifdef __cplusplus",
        'extern "C" {',
        "#endif",
        "",
        f"#define ZEN_PLUGIN_API_MAJOR {api['major']}",
        f"#define ZEN_PLUGIN_API_MINOR {api['minor']}",
        "",
        "#if defined(__GNUC__) || defined(__clang__)",
        '#define ZEN_PLUGIN_EXPORT __attribute__((visibility("default")))',
        "#if defined(ZEN_PLUGIN_BUILDING_HOST)",
        "#define ZEN_DEPRECATED(message)",
        "#else",
        "#define ZEN_DEPRECATED(message) __attribute__((deprecated(message)))",
        "#endif",
        "#else",
        "#define ZEN_PLUGIN_EXPORT",
        "#define ZEN_DEPRECATED(message)",
        "#endif",
        "",
        "/* --- Types ---------------------------------------------------------------------------- */",
        "",
    ]
    group = None
    for t in api["types"]:
        if t.get("group") and t["group"] != group:
            group = t["group"]
            out += [section(group), ""]
        dep = t.get("deprecated")
        attr = f" ZEN_DEPRECATED({c_string(deprecation_text(dep))})" if dep else ""
        out.append(comment(t["doc"], t["since"], dep))
        if t["kind"] == "callback":
            out.append(f"typedef {t['returns']} (*{t['name']})({params(t)});")
        elif t["kind"] == "opaque":
            out.append(f"typedef struct {t['name']} {t['name']};")
        elif t["kind"] == "enum":
            out.append(f"typedef enum {t['name']} {{")
            for v in t["values"]:
                if v.get("doc"):
                    out.append(f"    /** {v['doc']} */")
                out.append(f"    {v['name']} = {v['value']},")
            out.append(f"}}{attr} {t['name']};")
        elif t["kind"] == "struct":
            out.append(f"typedef struct {t['name']} {{")
            for f in t["fields"]:
                note = f" Since plugin API {f['since']}." if f.get("since") else ""
                out.append(f"    /** {f['doc']}{note} */")
                out.append(f"    {f['type']} {f['name']};")
            out.append(f"}}{attr} {t['name']};")
        out.append("")
    out += ["/* --- Functions of Zenolith ------------------------------------------------------------ */", ""]
    group = None
    for f in api["host_functions"]:
        if f.get("group") and f["group"] != group:
            group = f["group"]
            out += [section(group), ""]
        dep = f.get("deprecated")
        out.append(comment(f["doc"], f["since"], dep))
        attr = f"ZEN_DEPRECATED({c_string(deprecation_text(dep))}) " if dep else ""
        out.append(f"{attr}{f['returns']} {f['name']}({params(f)});")
        out.append("")
    out += ["/* --- Functions the plugin provides ----------------------------------------------------- */", ""]
    for f in api["plugin_functions"]:
        dep = f.get("deprecated")
        doc = f["doc"] + (" Required." if f.get("required") else "")
        out.append(comment(doc, f["since"], dep))
        out.append(f"ZEN_PLUGIN_EXPORT {f['returns']} {f['name']}({params(f)});")
        out.append("")
    out += ["#ifdef __cplusplus", "}", "#endif", "", "#endif /* ZENOLITH_PLUGIN_H */", ""]
    return "\n".join(out)


# --- Host side ------------------------------------------------------------------------------------

def default_return(returns, api=None):
    if returns == "void":
        return ""
    if returns.endswith("*"):
        return " NULL"
    kinds = {t["name"]: t["kind"] for t in (api or {}).get("types", [])}
    if kinds.get(returns) == "struct":
        return f" ({returns}){{0}}"
    if kinds.get(returns) == "enum":
        return f" ({returns})0"
    return " 0"


def generate(api, directory):
    directory = Path(directory)
    directory.mkdir(parents=True, exist_ok=True)
    funcs = api["host_functions"]
    table = [
        "/* SPDX-License-Identifier: GPL-3.0-or-later */",
        "/* Generated by tools/scripts/plugin_api.py - do not edit. Internal: Zenolith fills it in. */",
        "#pragma once",
        "#define ZEN_PLUGIN_BUILDING_HOST 1",
        "#include <zenolith/plugin.h>",
        "#ifdef __cplusplus",
        'extern "C" {',
        "#endif",
        "typedef struct zen_host_table {",
        "    uint32_t size;",
        "    /* A plugin called a deprecated function (caller: return address inside the plugin). */",
        "    void (*deprecated_called)(const char* name, const void* caller);",
    ]
    for f in funcs:
        table.append(f"    {f['returns']} (*{f['name']})({params(f)});")
    table += [
        "} zen_host_table;",
        "/* Private to Zenolith: plugins that use it are refused. */",
        '__attribute__((visibility("default"))) void zen_internal_set_host(const zen_host_table* host);',
        "#ifdef __cplusplus",
        "}",
        "#endif",
        "",
    ]
    (directory / "host_table.h").write_text("\n".join(table))

    exports = [
        "/* SPDX-License-Identifier: GPL-3.0-or-later */",
        "/* Generated by tools/scripts/plugin_api.py - do not edit. */",
        "/* libzenolith-plugin: the functions plugins call; each one hands over to Zenolith. */",
        '#include "host_table.h"',
        "#include <stddef.h>",
        "",
        "static const zen_host_table* g_host;",
        "",
        "void zen_internal_set_host(const zen_host_table* host) { g_host = host; }",
        "",
    ]
    for f in funcs:
        args = ", ".join(p["name"] for p in f["params"])
        call = f"g_host->{f['name']}({args})"
        exports.append(f"{f['returns']} {f['name']}({params(f)}) {{")
        if f.get("deprecated"):
            exports.append("    if (g_host && g_host->deprecated_called) {")
            exports.append(f"        g_host->deprecated_called({c_string(f['name'])}, __builtin_return_address(0));")
            exports.append("    }")
        exports.append(f"    if (!g_host || !g_host->{f['name']}) {{")
        exports.append(f"        return{default_return(f['returns'], api)};")
        exports.append("    }")
        exports.append(f"    {'return ' if f['returns'] != 'void' else ''}{call};")
        exports.append("}")
        exports.append("")
    (directory / "exports.c").write_text("\n".join(exports))

    names = "\n".join(f"    {f['name']};" for f in funcs)
    (directory / "exports.map").write_text(
        f"ZENOLITH_PLUGIN_{api['major']} {{\n  global:\n{names}\n}};\n"
        f"ZENOLITH_PLUGIN_PRIVATE {{\n  global:\n    zen_internal_set_host;\n  local: *;\n}} ZENOLITH_PLUGIN_{api['major']};\n")

    def cstr(text):
        return c_string(text or "")

    rows = []
    for kind, name, entry in items(api):
        dep = entry.get("deprecated")
        if dep:
            remaining = max(0, int(dep["removed_after_releases"]) - releases_since(dep["release"]))
            rows.append(f'    {{{cstr(name)}, {cstr(kind)}, {cstr(entry["since"])}, true, {cstr(dep.get("replacement"))}, '
                        f'{cstr(dep["reason"])}, {cstr(dep["api"])}, {cstr(dep["release"])}, {remaining}}},')
        else:
            rows.append(f'    {{{cstr(name)}, {cstr(kind)}, {cstr(entry["since"])}, false, "", "", "", "", 0}},')
    removed = [f'    {{{cstr(g["name"])}, {cstr(g["kind"])}, {cstr(g["removed_in"])}, {cstr(g.get("replacement"))}, {cstr(g["reason"])}}},'
               for g in api.get("removed", [])]
    required = [f"    {cstr(f['name'])}," for f in api["plugin_functions"] if f.get("required")]
    data = [
        "// SPDX-License-Identifier: GPL-3.0-or-later",
        "// Generated by tools/scripts/plugin_api.py - do not edit.",
        "#include <zen/plugins/ApiData.h>",
        "",
        "namespace zen::plugins::api {",
        "",
        f"const int kMajor = {api['major']};",
        f"const int kMinor = {api['minor']};",
        "",
        "const ApiSymbol kSymbols[] = {",
        *rows,
        "};",
        "const std::size_t kSymbolCount = sizeof(kSymbols) / sizeof(kSymbols[0]);",
        "",
        "const RemovedSymbol kRemoved[] = {",
        *removed,
        '    {"", "", "", "", ""},',
        "};",
        f"const std::size_t kRemovedCount = {len(removed)};",
        "",
        "const char* const kRequiredPluginFunctions[] = {",
        *required,
        "};",
        f"const std::size_t kRequiredPluginFunctionCount = {len(required)};",
        "",
        "} // namespace zen::plugins::api",
        "",
    ]
    (directory / "api_data.cpp").write_text("\n".join(data))


def last_release_api():
    """(tag, definition) at the newest release tag v<version>; (None, None) if there is none."""
    try:
        tags = subprocess.run(["git", "-C", str(ROOT), "tag", "--list", "v*", "--sort=-v:refname"],
                              check=True, capture_output=True, text=True).stdout.split()
    except (OSError, subprocess.CalledProcessError):
        return None, None
    for tag in tags:
        shown = subprocess.run(["git", "-C", str(ROOT), "show", f"{tag}:sdk/api/plugin-api.json"],
                               capture_output=True, text=True)
        if shown.returncode == 0:
            return tag, json.loads(shown.stdout)
        return tag, None  # newest release had no plugin API yet
    return None, None


# REUSE-IgnoreEnd


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = parser.add_subparsers(dest="command", required=True)
    sub.add_parser("header")
    gen = sub.add_parser("generate")
    gen.add_argument("directory")
    chk = sub.add_parser("check")
    chk.add_argument("--baseline", help="plugin-api.json of the last release")
    chk.add_argument("--last-release", action="store_true", help="compare with the newest release tag v*")
    chk.add_argument("--api", default=str(API_FILE), help=argparse.SUPPRESS)
    chk.add_argument("--no-header", action="store_true", help=argparse.SUPPRESS)
    args = parser.parse_args()

    if args.command == "header":
        sys.stdout.write(header(load()))
        return 0
    if args.command == "generate":
        api = load()
        errors = validate(api)
        if errors:
            print("\n".join(f"plugin-api.json: {e}" for e in errors), file=sys.stderr)
            return 1
        generate(api, args.directory)
        return 0

    api = load(args.api)
    errors = validate(api)
    if not args.no_header:
        current = HEADER_FILE.read_text(encoding="utf-8") if HEADER_FILE.exists() else ""
        if current != header(api):
            errors.append(f"{HEADER_FILE.relative_to(ROOT)} is out of date: run "
                          "tools/scripts/plugin_api.py header > sdk/include/zenolith/plugin.h")
    if args.baseline:
        errors += compatibility(load(args.baseline), api)
    elif args.last_release:
        tag, old = last_release_api()
        if old is None:
            print(f"plugin API: no release with a plugin API yet ({tag or 'no release tag'}): nothing to compare")
        else:
            errors += [f"compared with {tag}: {e}" for e in compatibility(old, api)]
    for e in errors:
        print(f"plugin API: {e}", file=sys.stderr)
    if not errors:
        print(f"plugin API {api['major']}.{api['minor']}: ok")
    return 1 if errors else 0


if __name__ == "__main__":
    sys.exit(main())
