#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Changelog built from single files (changelog/, format: changelog/README.md).

    changelog.py check                     validate entries (test changelog_valid)
    changelog.py cpp <output.cpp>          generate the data for the app's "What's New" dialog
    changelog.py notes <version|unreleased> [--lang en|de]
                                           Markdown for the release notes (GitHub)
    changelog.py release <version> [--date YYYY-MM-DD]
                                           move unreleased/ to <version>/
"""
from __future__ import annotations

import datetime as dt
import json
import re
import subprocess
import sys
from dataclasses import asdict, dataclass, field
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
LOG = ROOT / "changelog"
UNRELEASED = "unreleased"
TYPES = {"new": ("New", "Neu"), "improved": ("Improved", "Verbessert"), "fixed": ("Fixed", "Behoben")}
NAME = re.compile(r"^\d{4}-\d{2}-\d{2}-\d{2}-[a-z0-9-]+\.md$")
VERSION = re.compile(r"^\d+\.\d+\.\d+$")
ID_PATTERN = re.compile(r"^[A-Z][A-Z0-9]*(?:-[A-Z0-9]+)+$")
# Optional local feature inventory (not part of the repository); with it, IDs must exist there
INVENTORY = ROOT / "docs/02-feature-inventory.md"


@dataclass
class Entry:
    file: str
    date: str
    type: str
    ids: list[str]
    title_en: str
    title_de: str
    text_en: str
    text_de: str


@dataclass
class Release:
    version: str  # "" = not released yet
    date: str
    entries: list[Entry] = field(default_factory=list)


class FormatError(Exception):
    pass


def parse_front(text: str, where: str) -> tuple[dict[str, str], str]:
    if not text.startswith("---\n"):
        raise FormatError(f"{where}: does not start with ---")
    end = text.find("\n---\n", 4)
    if end < 0:
        raise FormatError(f"{where}: header without closing ---")
    head: dict[str, str] = {}
    for line in text[4:end].splitlines():
        if not line.strip():
            continue
        key, sep, value = line.partition(":")
        if not sep:
            raise FormatError(f"{where}: header line without colon: {line!r}")
        head[key.strip()] = value.strip()
    return head, text[end + 5:]


def parse_entry(path: Path) -> Entry:
    where = str(path.relative_to(ROOT))
    if not NAME.match(path.name):
        raise FormatError(f"{where}: file name must be YYYY-MM-DD-NN-short-name.md")
    head, body = parse_front(path.read_text(encoding="utf-8"), where)
    for key in ("type", "title", "title_de"):
        if not head.get(key):
            raise FormatError(f"{where}: field '{key}' is missing")
    if head["type"] not in TYPES:
        raise FormatError(f"{where}: type must be one of {', '.join(TYPES)}")
    en, sep, de = body.partition("<!-- de -->")
    if not sep or not en.strip() or not de.strip():
        raise FormatError(f"{where}: English text, then <!-- de -->, then German text")
    ids = [i.strip() for i in head.get("ids", "").split(",") if i.strip()]
    return Entry(path.name, path.name[:10], head["type"], ids, head["title"], head["title_de"],
                 " ".join(en.split()), " ".join(de.split()))


def load() -> list[Release]:
    releases = []
    for folder in sorted((p for p in LOG.iterdir() if p.is_dir()), reverse=True):
        if folder.name == UNRELEASED:
            release = Release("", "")
        elif VERSION.match(folder.name):
            info = folder / "_version.md"
            if not info.exists():
                raise FormatError(f"changelog/{folder.name}: _version.md is missing")
            head, _ = parse_front(info.read_text(encoding="utf-8"), str(info.relative_to(ROOT)))
            release = Release(folder.name, head.get("date", ""))
        else:
            raise FormatError(f"changelog/{folder.name}: neither a version nor {UNRELEASED}")
        release.entries = [parse_entry(p) for p in sorted(folder.glob("*.md"), reverse=True)
                           if p.name != "_version.md"]
        releases.append(release)
    # unreleased first, then versions descending
    key = lambda r: (r.version == "", tuple(int(x) for x in r.version.split(".")) if r.version else ())
    return sorted(releases, key=key, reverse=True)


def known_ids() -> set[str] | None:
    if not INVENTORY.exists():
        return None
    text = INVENTORY.read_text(encoding="utf-8")
    return set(re.findall(r"^\| ([A-Z][A-Z0-9]*(?:-[A-Z0-9]+)+) \|", text, re.M))


def check() -> int:
    try:
        releases = load()
    except FormatError as e:
        print(e)
        return 1
    ids = known_ids()
    # without the inventory only the form of the IDs is checked (e.g. FX-BLUR-03)
    bad = [f"{e.file}: unknown ID {i}" for r in releases for e in r.entries for i in e.ids
           if (i not in ids if ids is not None else not ID_PATTERN.match(i))]
    for line in bad:
        print(line)
    return 1 if bad else 0


def cpp(out: Path) -> None:
    data = json.dumps([asdict(r) for r in load()], ensure_ascii=False, separators=(",", ":"))
    text = ("// Generated by tools/scripts/changelog.py from changelog/ – do not edit.\n"
            "namespace zen::ui::changelog_data {\n"
            f"extern const char kJson[] = R\"zenolith({data})zenolith\";\n"
            "} // namespace zen::ui::changelog_data\n")
    if not out.exists() or out.read_text(encoding="utf-8") != text:
        out.parent.mkdir(parents=True, exist_ok=True)
        out.write_text(text, encoding="utf-8")


def notes(version: str, lang: str) -> str:
    wanted = "" if version == UNRELEASED else version
    release = next((r for r in load() if r.version == wanted), None)
    if release is None:
        raise SystemExit(f"no entries for {version}")
    de = lang == "de"
    out = []
    for kind, (name_en, name_de) in TYPES.items():
        items = [e for e in release.entries if e.type == kind]
        if items:
            out.append(f"### {name_de if de else name_en}\n")
            out += [f"- **{e.title_de if de else e.title_en}** – {e.text_de if de else e.text_en}" for e in items]
            out.append("")
    return "\n".join(out)


def release(version: str, date: str) -> None:
    if not VERSION.match(version):
        raise SystemExit("version must be X.Y.Z")
    source, target = LOG / UNRELEASED, LOG / version
    if target.exists():
        raise SystemExit(f"changelog/{version} already exists")
    files = sorted(source.glob("*.md"))
    if not files:
        raise SystemExit("no entries in changelog/unreleased")
    target.mkdir()
    (target / "_version.md").write_text(f"---\ndate: {date}\n---\n", encoding="utf-8")
    for f in files:
        subprocess.run(["git", "mv", str(f), str(target / f.name)], cwd=ROOT, check=True)
    subprocess.run(["git", "add", str(target / "_version.md")], cwd=ROOT, check=True)
    print(f"moved {len(files)} entries to changelog/{version}/")


def main(argv: list[str]) -> int:
    if not argv:
        print(__doc__)
        return 2
    cmd, rest = argv[0], argv[1:]
    opt = lambda name, default: rest[rest.index(name) + 1] if name in rest else default
    if cmd == "check":
        return check()
    if cmd == "cpp" and rest:
        cpp(Path(rest[0]))
        return 0
    if cmd == "notes" and rest:
        print(notes(rest[0], opt("--lang", "en")))
        return 0
    if cmd == "release" and rest:
        release(rest[0], opt("--date", dt.date.today().isoformat()))
        return 0
    print(__doc__)
    return 2


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
