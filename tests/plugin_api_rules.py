#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Rules of tools/scripts/plugin_api.py: what counts as a compatible change of the plugin API."""
import copy
import importlib.util
import pathlib
import sys
import tempfile

ROOT = pathlib.Path(__file__).resolve().parents[1]
spec = importlib.util.spec_from_file_location("plugin_api", ROOT / "tools" / "scripts" / "plugin_api.py")
api_tool = importlib.util.module_from_spec(spec)
spec.loader.exec_module(api_tool)

base = api_tool.load()
failures = []


def expect(name, errors, fragment):
    if fragment is None:
        if errors:
            failures.append(f"{name}: expected no error, got {errors}")
    elif not any(fragment in e for e in errors):
        failures.append(f"{name}: expected an error with '{fragment}', got {errors}")


def changed(change):
    new = copy.deepcopy(base)
    change(new)
    return new


def fn(api, name):
    return next(f for f in api["host_functions"] if f["name"] == name)


def deprecate(f, release="2027.1.1", after=1):
    f["deprecated"] = {"api": "1.1", "release": release, "removed_after_releases": after,
                       "replacement": "zen_log2", "reason": "Test."}


def add_log2(api, since="1.1"):
    api["host_functions"].append({"name": "zen_log2", "since": since, "returns": "void",
                                  "params": [], "doc": "New."})


expect("unchanged", api_tool.compatibility(base, base), None)
expect("valid", api_tool.validate(base), None)

# Additions need a new minor version and the right 'since'.
expect("added without minor", api_tool.compatibility(base, changed(lambda a: add_log2(a, "1.0"))), "need a new minor version")
new = changed(lambda a: (add_log2(a), a.update(minor=1)))
expect("added with minor", api_tool.compatibility(base, new), None)
expect("added, wrong since", api_tool.compatibility(base, changed(lambda a: (add_log2(a, "1.0"), a.update(minor=1)))), "its 'since' must be 1.1")

# Changing a signature within a major version.
expect("signature changed", api_tool.compatibility(base, changed(lambda a: fn(a, "zen_log")["params"].pop())), "changed incompatibly")

# Struct fields may only be added at the end.
def add_field(a, front):
    info = next(t for t in a["types"] if t["name"] == "zen_plugin_info")
    field = {"name": "extra", "type": "uint32_t", "doc": "New.", "since": "1.1"}
    info["fields"].insert(0 if front else len(info["fields"]), field)
    a["minor"] = 1
expect("field at end", api_tool.compatibility(base, changed(lambda a: add_field(a, False))), None)
expect("field in front", api_tool.compatibility(base, changed(lambda a: add_field(a, True))), "changed incompatibly")

# Removing: only with a new major version, after deprecation and its period.
def remove_log(a, major=2):
    a["host_functions"] = [f for f in a["host_functions"] if f["name"] != "zen_log"]
    a["major"], a["minor"] = major, 0
expect("removed in same major", api_tool.compatibility(base, changed(lambda a: remove_log(a, 1))), "without a new major version")
expect("removed without deprecation", api_tool.compatibility(base, changed(remove_log)), "without being deprecated first")

deprecated = changed(lambda a: (add_log2(a), deprecate(fn(a, "zen_log")), a.update(minor=1)))
expect("deprecation valid", api_tool.validate(deprecated), None)
expect("deprecating is compatible", api_tool.compatibility(base, deprecated), None)
expect("deprecation period too short", api_tool.validate(changed(lambda a: (add_log2(a), deprecate(fn(a, "zen_log"), after=0)))),
       "at least 1")

with tempfile.TemporaryDirectory() as changelog:
    api_tool.CHANGELOG = pathlib.Path(changelog)
    removed = changed(lambda a: (add_log2(a), remove_log(a)))
    expect("removed too early", api_tool.compatibility(deprecated, removed), "too early")
    (pathlib.Path(changelog) / "2027.1.1").mkdir()  # the release that deprecated it: doesn't count
    expect("still too early", api_tool.compatibility(deprecated, removed), "too early")
    (pathlib.Path(changelog) / "2027.2.5").mkdir()
    expect("removed without tombstone", api_tool.compatibility(deprecated, removed), "add it to 'removed'")
    removed["removed"].append({"name": "zen_log", "kind": "host_function", "removed_in": "2.0",
                               "replacement": "zen_log2", "reason": "Test."})
    expect("removed after period", api_tool.compatibility(deprecated, removed), None)
    expect("removed still defined", api_tool.validate(changed(lambda a: a["removed"].append(
        {"name": "zen_log", "kind": "host_function", "removed_in": "2.0", "reason": "x"}))), "still part of the API")

# Header: deprecated functions carry the attribute with the period.
header = api_tool.header(deprecated)
expect("header attribute", [] if 'ZEN_DEPRECATED("Deprecated since plugin API 1.1 (Zenolith 2027.1.1)' in header
       else ["missing"], None)

for failure in failures:
    print(failure, file=sys.stderr)
print(f"{len(failures)} failure(s)")
sys.exit(1 if failures else 0)
