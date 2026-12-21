#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Packs a plugin folder into a .zenplugin file that Zenolith can install.

    zenplugin.py pack <folder> [-o <file>.zenplugin]
    zenplugin.py check <file>.zenplugin [--json]

check --json prints what a catalog entry needs (id, version, api, architectures, sha256, …).

The folder holds manifest.json, lib/<architecture>/<library> (one or more architectures) and
optionally translations/, icons/, README and LICENSE files. Nothing else is packed.
"""
import argparse
import hashlib
import json
import pathlib
import re
import sys
import zipfile

ID = re.compile(r"^[A-Za-z0-9][A-Za-z0-9._-]*$")
TOP_LEVEL = {"manifest.json", "lib", "translations", "icons"}
EXTRA_FILES = re.compile(r"^(README|LICENSE|COPYING|NOTICE)(\.[A-Za-z]+)?$")


def fail(message):
    print(f"zenplugin: {message}", file=sys.stderr)
    sys.exit(1)


def check_manifest(manifest, names):
    for key in ("id", "name", "version", "api", "library"):
        if not isinstance(manifest.get(key), str) or not manifest[key]:
            fail(f"manifest.json needs \"{key}\"")
    if not ID.match(manifest["id"]):
        fail("the id may only contain letters, digits, '.', '_' and '-'")
    if not re.match(r"^\d+\.\d+$", manifest["api"]):
        fail("\"api\" must look like \"1.0\"")
    if "/" in manifest["library"]:
        fail("\"library\" is a file name, without folders")
    architectures = sorted({n.split("/")[1] for n in names
                            if n.startswith("lib/") and n.count("/") == 2 and n.endswith("/" + manifest["library"])})
    if not architectures:
        fail(f"no lib/<architecture>/{manifest['library']}")
    return architectures


def pack(folder, output):
    folder = pathlib.Path(folder)
    manifest_path = folder / "manifest.json"
    if not manifest_path.is_file():
        fail(f"{folder} has no manifest.json")
    manifest = json.loads(manifest_path.read_text(encoding="utf-8"))
    files = []
    for path in sorted(folder.rglob("*")):
        relative = path.relative_to(folder).as_posix()
        top = relative.split("/")[0]
        if path.is_symlink():
            fail(f"{relative}: links are not allowed")
        if not path.is_file() or (top not in TOP_LEVEL and not EXTRA_FILES.match(relative)):
            continue
        files.append((path, relative))
    architectures = check_manifest(manifest, [r for _, r in files])
    output = pathlib.Path(output or f"{manifest['id']}-{manifest['version']}.zenplugin")
    with zipfile.ZipFile(output, "w", zipfile.ZIP_DEFLATED) as archive:
        for path, relative in files:
            # Fixed dates and permissions: the same folder always gives the same package.
            info = zipfile.ZipInfo(relative, date_time=(1980, 1, 1, 0, 0, 0))
            info.compress_type = zipfile.ZIP_DEFLATED
            info.external_attr = 0o644 << 16
            archive.writestr(info, path.read_bytes())
    print(f"{output}: {manifest['id']} {manifest['version']} for {', '.join(architectures)}")


def check(file, as_json=False):
    with zipfile.ZipFile(file) as archive:
        names = archive.namelist()
        if "manifest.json" not in names:
            fail("no manifest.json")
        for name in names:
            if name.startswith("/") or ".." in name.split("/") or "\\" in name:
                fail(f"{name}: path not allowed")
        manifest = json.loads(archive.read("manifest.json"))
        architectures = check_manifest(manifest, names)
    if as_json:
        info = {key: manifest.get(key, "") for key in
                ("id", "name", "version", "api", "library", "author", "license", "homepage", "description")}
        info["architectures"] = architectures
        info["sha256"] = hashlib.sha256(pathlib.Path(file).read_bytes()).hexdigest()
        print(json.dumps(info, indent=2, ensure_ascii=False))
        return
    print(f"{file}: {manifest['id']} {manifest['version']} for {', '.join(architectures)}")


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = parser.add_subparsers(dest="command", required=True)
    p = sub.add_parser("pack", help="pack a plugin folder")
    p.add_argument("folder")
    p.add_argument("-o", "--output")
    c = sub.add_parser("check", help="check a .zenplugin file")
    c.add_argument("file")
    c.add_argument("--json", action="store_true", help="print the facts as JSON")
    args = parser.parse_args()
    if args.command == "pack":
        pack(args.folder, args.output)
    else:
        check(args.file, args.json)


if __name__ == "__main__":
    main()
