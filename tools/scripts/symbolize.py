#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Turns the [stack] of a crash report into functions, files and lines.

    symbolize.py <crash report (.zip or report.txt)> [--symbols <folder or .tar.xz>]

The report names the build ("build-id:"). The matching <build id>.debug comes from --symbols (a
folder or the debug-symbols archive of a release) or, without it, is downloaded from the release
or nightly build named in "version:" (its Zenolith-…-debug-symbols.tar.xz). Needs addr2line
(binutils). Only frames inside Zenolith itself are resolved; Qt and system libraries stay as they
are.
"""
from __future__ import annotations

import json
import re
import shutil
import subprocess
import sys
import tarfile
import tempfile
import urllib.request
import zipfile
from pathlib import Path

OWNER = "dotnomi"
REPO, NIGHTLY_REPO = f"{OWNER}/zenolith", f"{OWNER}/zenolith-nightly"
# backtrace_symbols: "/usr/bin/zenolith(+0x5a3b2) [0x55d0c8e5a3b2]" or "…(symbol+0x2c) […]"
FRAME = re.compile(r"^(?P<module>[^(\s]+)\((?P<symbol>[^)+]*)\+?(?P<offset>0x[0-9a-f]+)?\)\s*\[(?P<address>0x[0-9a-f]+)\]")


def field(report: str, name: str) -> str:
    match = re.search(rf"^{name}: *(.+)$", report, re.MULTILINE)
    return match.group(1).strip() if match else ""


def api(url: str):
    request = urllib.request.Request(url, headers={"Accept": "application/vnd.github+json"})
    with urllib.request.urlopen(request, timeout=30) as response:
        return json.load(response)


def symbols_url(version: str) -> str:
    """Download URL of the debug symbols of a version: release 2026.12.137 or nightly
    …+nightly.<n>.<commit>."""
    nightly = re.search(r"\+nightly\.\d+\.([0-9a-f]{7})$", version)
    if nightly:
        commit = nightly.group(1)
        releases = api(f"https://api.github.com/repos/{NIGHTLY_REPO}/releases?per_page=100")
        release = next((r for r in releases if r["tag_name"].endswith("-" + commit)), None)
    else:
        try:
            release = api(f"https://api.github.com/repos/{REPO}/releases/tags/v{version}")
        except OSError:
            release = None
    if not release:
        raise SystemExit(f"No release found for version {version}. Pass --symbols.")
    asset = next((a for a in release["assets"] if a["name"].endswith("-debug-symbols.tar.xz")), None)
    if not asset:
        raise SystemExit(f"{release['tag_name']} has no debug symbols (built before they were published).")
    return asset["browser_download_url"]


def debug_file(build_id: str, symbols: Path, work: Path) -> Path:
    name = f"{build_id}.debug"
    if symbols.is_dir():
        found = symbols / name
    else:
        with tarfile.open(symbols) as archive:
            member = next((m for m in archive.getmembers() if Path(m.name).name == name and m.isfile()), None)
            if member is None:
                raise SystemExit(f"{symbols.name} has no symbols for build {build_id}.")
            member.name = name
            archive.extract(member, work, filter="data")
        found = work / name
    if not found.exists():
        raise SystemExit(f"No {name} in {symbols}.")
    return found


def resolve(debug: Path, offsets: list[str]) -> list[str]:
    """addr2line for several offsets at once: "function at file:line" each (inlined frames joined)."""
    result = subprocess.run(["addr2line", "-e", str(debug), "-f", "-C", "-i", "-p", *offsets],
                            capture_output=True, text=True, check=True, env={"LC_ALL": "C", "PATH": "/usr/bin:/bin"})
    # With -i, inlined frames follow as " (inlined by) …" lines: one entry per input offset.
    entries: list[str] = []
    # Paths of the build machine → paths in the repository (src/…)
    for line in (re.sub(r"\S*/(src|tests)/", r"\1/", line) for line in result.stdout.splitlines()):
        if line.startswith(" (inlined by)") and entries:
            entries[-1] += "\n      " + line.strip()
        else:
            entries.append(line)
    return entries


def demangle(line: str) -> str:
    """Library frames with a symbol: readable C++ names (c++filt), if available."""
    if not shutil.which("c++filt"):
        return line
    return re.sub(r"\((_Z[^+)]+)", lambda m: "(" + subprocess.run(["c++filt", m.group(1)], capture_output=True,
                                                                   text=True).stdout.strip(), line)


def main(argv: list[str]) -> int:
    if not argv or argv[0] in ("-h", "--help"):
        print(__doc__)
        return 0 if argv else 2
    source = Path(argv[0])
    if zipfile.is_zipfile(source):
        with zipfile.ZipFile(source) as archive:
            report = archive.read("report.txt").decode("utf-8", errors="replace")
    else:
        report = source.read_text(encoding="utf-8", errors="replace")
    symbols_arg = argv[argv.index("--symbols") + 1] if "--symbols" in argv else ""
    build_id, version = field(report, "build-id"), field(report, "version")
    if not build_id:
        raise SystemExit("The report has no build-id line.")
    if not shutil.which("addr2line"):
        raise SystemExit("addr2line is missing (package binutils).")
    stack = report.split("[stack]", 1)[1].split("\n[", 1)[0] if "[stack]" in report else ""
    frames = [line.strip() for line in stack.splitlines() if line.strip()]

    with tempfile.TemporaryDirectory() as tmp:
        work = Path(tmp)
        if symbols_arg:
            symbols = Path(symbols_arg)
        else:
            url = symbols_url(version)
            print(f"Downloading {url.rsplit('/', 1)[-1]} …", file=sys.stderr)
            symbols = work / "symbols.tar.xz"
            urllib.request.urlretrieve(url, symbols)
        debug = debug_file(build_id, symbols, work)

        # Frames inside the program: "<program>(+0x…)". A return address points behind the call:
        # one byte back lands on the calling line. Not so for the crash handler (frame 0) and the
        # frame that crashed, which follows the signal trampoline in libc.
        own = []
        modules = [FRAME.match(line) for line in frames]
        for index, match in enumerate(modules):
            if not (match and match.group("offset") and not match.group("symbol")
                    and "zenolith" in Path(match.group("module")).name.lower()):
                continue
            previous = modules[index - 1] if index else None
            exact = index == 0 or (index == 2 and previous is not None and "libc" in previous.group("module"))
            own.append((index, hex(int(match.group("offset"), 16) - (0 if exact else 1))))
        names = resolve(debug, [offset for _, offset in own]) if own else []
        resolved = {index: name for (index, _), name in zip(own, names)}

    print(f"version {version}, build {build_id}\n")
    for index, line in enumerate(frames):
        if index in resolved:
            print(f"#{index:<2} {resolved[index]}")
        else:
            print(f"#{index:<2} {demangle(line)}")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
