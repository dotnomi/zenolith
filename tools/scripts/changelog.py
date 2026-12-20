#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Changelog built from single files (changelog/, format: changelog/README.md).

    changelog.py check                     validate entries (test changelog_valid)
    changelog.py cpp <output.cpp>          generate the data for the app's "What's New" dialog
    changelog.py notes <version|unreleased> [--lang en|de]
                                           Markdown list of the changes
    changelog.py page <version|unreleased> --repo <owner/name> --sha <commit> [--dist <dir>]
                      [--ppa <owner/name>] [--copr <owner/name>] [--since <previous nightly tag>]
                      [--release-repo <owner/name>] [--tag <tag>]
                                           GitHub release page: install instructions,
                                           changes (English), downloads
    changelog.py summary <title> --url <release page> --version <version> --repo <owner/name>
                         --sha <commit> --dist <dir>
                                           short build summary: link, version, files, checksums
    changelog.py commits <output>          write the commit ids of the unreleased entries to a file
                                           (COMMITS in source packages, which have no Git history)
    changelog.py release                   move unreleased/ to the folder of the next version
                                           (tools/scripts/version.py next); merge it as a release pull request

Entries that are not released yet show as nightly, with the short id of the commit on main that
added the file (for a pull request its merge commit), taken from the Git history or, without it,
from the COMMITS file of a source package.
"""
from __future__ import annotations

import datetime as dt
import json
import re
import subprocess
import sys
import urllib.parse
from dataclasses import asdict, dataclass, field
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
LOG = ROOT / "changelog"
UNRELEASED = "unreleased"
TYPES = {
    "new": ("New", "Neu"),
    "improved": ("Improved", "Verbessert"),
    "fixed": ("Fixed", "Behoben"),
    "removed": ("Removed", "Entfernt"),
}
NAME = re.compile(r"^\d{4}-\d{2}-\d{2}-\d{2}-[a-z0-9-]+\.md$")
VERSION = re.compile(r"^\d{4}\.(?:[1-9]|1[0-2])\.\d+$")  # YEAR.MONTH.NUMBER (version.py)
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
    commit: str = ""  # short id of the commit on main that added a change that is not released yet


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


COMMIT_ID_LENGTH = 7


COMMITS = ROOT / "COMMITS"  # source packages: "<entry file> <commit>" per line, instead of Git


def added_in(path: Path) -> str:
    """Short id of the commit on main (first parent: the merge commit of a pull request) that added
    the file, from Git or, without Git, from COMMITS; empty for files that are not committed yet."""
    try:
        commit = subprocess.run(
            ["git", "-C", str(ROOT), "log", "--first-parent", "--diff-filter=A", "--format=%H", "-1", "--",
             str(path.relative_to(ROOT))], capture_output=True, text=True, check=True).stdout.strip()
    except (OSError, subprocess.CalledProcessError):
        return packaged_commits().get(path.name, "")
    return commit[:COMMIT_ID_LENGTH]


def packaged_commits() -> dict[str, str]:
    """Commit ids from the COMMITS file of a source package (empty without one)."""
    if not COMMITS.exists():
        return {}
    pairs = (line.split() for line in COMMITS.read_text(encoding="utf-8").splitlines())
    return {pair[0]: pair[1] for pair in pairs if len(pair) == 2}


def write_commits(out: Path) -> None:
    """COMMITS for a source package: the commit ids Git knows for the unreleased entries."""
    unreleased = next((r for r in load() if not r.version), None)
    lines = [f"{e.file} {e.commit}" for e in (unreleased.entries if unreleased else []) if e.commit]
    out.write_text("".join(line + "\n" for line in lines), encoding="utf-8")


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
        if not release.version:
            for entry in release.entries:
                entry.commit = added_in(folder / entry.file)
        releases.append(release)
    # unreleased first, then versions descending
    key = lambda r: (r.version == "", int(r.version.split(".")[2]) if r.version else 0)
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


def human_size(size: int) -> str:
    for unit in ("B", "KB", "MB", "GB"):
        if size < 1024 or unit == "GB":
            return f"{size:.0f} {unit}" if unit == "B" else f"{size:.1f} {unit}"
        size /= 1024
    return ""


KIND_COLORS = {"new": "2e8b4a", "improved": "c28a00", "fixed": "1f6fd6", "removed": "d93445"}  # as in the app
ACCENT = "7c3aed"


def badge(label: str, message: str, color: str) -> str:
    """Static shields.io badge as Markdown image."""
    esc = lambda text: urllib.parse.quote(text.replace("-", "--").replace("_", "__"), safe="")
    return f"![{label}: {message}](https://img.shields.io/badge/{esc(label)}-{esc(message)}-{color})"


def commit_titles(rev_range: str) -> list[tuple[str, str]]:
    """(short id, first line of the message) of the commits on main in `rev_range`, newest first;
    empty without Git."""
    try:
        result = subprocess.run(["git", "-C", str(ROOT), "log", "--first-parent", "--format=%h%x09%s",
                                 f"--abbrev={COMMIT_ID_LENGTH}", rev_range], capture_output=True, text=True)
    except OSError:
        return []
    if result.returncode != 0:
        return []
    return [tuple(line.split("\t", 1)) for line in result.stdout.splitlines() if "\t" in line]


def first_parent_commits(rev_range: str) -> set[str] | None:
    """Short ids of the commits on main in `rev_range` (e.g. "a1b2c3d..e4f5a6b" or one commit for
    its whole history); None without Git or if Git doesn't know the commits."""
    try:
        result = subprocess.run(["git", "-C", str(ROOT), "rev-list", "--first-parent", rev_range],
                                capture_output=True, text=True)
    except OSError:
        return None
    if result.returncode != 0:
        return None
    return {line[:COMMIT_ID_LENGTH] for line in result.stdout.split()}


def commit_date(sha: str) -> str:
    """Date of a commit, or "" without Git (package builds on Launchpad and COPR have none)."""
    try:
        result = subprocess.run(["git", "-C", str(ROOT), "show", "-s", "--format=%cs", sha],
                                capture_output=True, text=True)
    except OSError:
        return ""
    return result.stdout.strip() if result.returncode == 0 else ""


def use_on(name: str) -> str:
    """Which systems a download is for, from its file name."""
    machine = "ARM 64-bit" if re.search(r"(aarch64|arm64)\.", name) else "PC (x86_64)"
    if name.endswith(".AppImage"):
        return f"any Linux, no installation needed · {machine}"
    if name.endswith(".deb"):
        return f"Ubuntu 24.04, Zorin OS 18, Linux Mint 22 · {machine}"
    if name.endswith(".rpm"):
        fedora = re.search(r"fedora(\d+)", name)
        return f"Fedora {fedora.group(1)} · {machine}" if fedora else f"Fedora · {machine}"
    return "building it yourself"


def page(version: str, repo: str, sha: str, dist: Path | None, release_repo: str = "", tag: str = "",
         ppa: str = "", copr: str = "", since: str = "") -> str:
    """Markdown for the GitHub release of a release or nightly build.
    `repo` holds the code (commit links), `release_repo` and `tag` the release with the downloads
    (nightly builds: their own repository, tag nightly-<time>-<commit>), `ppa` and `copr` the
    package repositories for Ubuntu and Fedora (owner/name; empty = not mentioned). `since` is the
    tag of the previous nightly build: its page then leads with what changed since that build.
    English only: the program shows the German text."""
    nightly = version == UNRELEASED
    release = next((r for r in load() if r.version == ("" if nightly else version)), None)
    entries = release.entries if release else []
    new_entries = None  # nightly builds with a previous build: the changes since that one
    if nightly:
        # Only what this commit contains (the page may be written later, from a newer checkout).
        reachable = first_parent_commits(sha)
        if reachable is not None:
            entries = [e for e in entries if not e.commit or e.commit in reachable]
        added = first_parent_commits(f"{since.rsplit('-', 1)[-1]}..{sha}") if since else None
        if added is not None:
            new_entries = [e for e in entries if not e.commit or e.commit in added]
    base = f"https://github.com/{repo}"
    releases = f"https://github.com/{release_repo or repo}/releases"
    tag = tag or ("nightly-" + sha[:COMMIT_ID_LENGTH] if nightly else "v" + version)
    downloads = f"{releases}/download/{tag}"
    files = sorted(p for p in dist.iterdir() if p.is_file()) if dist and dist.is_dir() else []
    # Per kind the PC build (x86_64/amd64) first: it is the one linked at the top.
    pc_first = lambda p: (not re.search(r"(x86_64|amd64)\.", p.name), p.name)
    of_kind = lambda suffix: sorted((p for p in files if p.name.endswith(suffix)), key=pc_first)
    appimages, debs, rpms = of_kind(".AppImage"), of_kind(".deb"), of_kind(".rpm")
    first = lambda found: found[0].name if found else None
    appimage, deb, rpm = first(appimages), first(debs), first(rpms)
    source = next((p.name for p in files if p.name.startswith("zenolith-") and p.name.endswith(".tar.gz")), None)
    short = sha[:COMMIT_ID_LENGTH]
    date = commit_date(sha) if nightly else (release.date if release else "")

    # Header: title, one sentence, badges, quick links
    # GitHub shows the release title above, and turns every line break of a release body into a
    # visible one: no heading of its own, one line per paragraph.
    out = ['<div align="center">', ""]
    intro = ("Nightly build of the current state of `main`. Zenolith is a native image editor for Linux."
             if nightly else "Stable release of Zenolith, a native image editor for Linux.")
    out += [intro, ""]
    badges = [badge("commit", short, ACCENT)]
    if date:
        badges.append(badge("built" if nightly else "released", date, "555555"))
    counts = {kind: sum(e.type == kind for e in (entries if new_entries is None else new_entries)) for kind in TYPES}
    badges += [badge(TYPES[kind][0].lower(), str(n), KIND_COLORS[kind]) for kind, n in counts.items() if n]
    if new_entries == []:  # a nightly build without user-visible changes since the previous one
        badges.append(badge("changes", "none", "555555"))
    out += [" ".join(badges), ""]
    links = []
    if appimage:
        links.append(f"**[Download AppImage]({downloads}/{appimage})**")
    if deb:
        links.append(f"[Debian package]({downloads}/{deb})")
    if rpm:
        links.append(f"[Fedora package]({downloads}/{rpm})")
    links += [f"[All nightly builds]({releases})" if nightly else f"[All releases]({releases})",
              f"[Main repository]({base})", f"[Report a bug]({base}/issues)"]
    out += [" · ".join(links), "", "</div>", ""]
    if nightly:
        out += ["> [!WARNING]", "> Nightly builds contain the newest changes and can be unstable. Keep backups "
                f"of your images. For everyday use, install a [stable release]({base}/releases).", ""]

    out += ["## Contents", "", "- [Install](#install)", "- [What's new](#whats-new)", ""]

    out += ["## Install", ""]
    listed = appimages + debs + rpms + [p for p in files if p.name == source]
    if listed:
        out += ["| File | Use it on | Size |", "|---|---|---|"]
        out += [f"| [`{p.name}`]({downloads}/{p.name}) | {use_on(p.name)} | {human_size(p.stat().st_size)} |"
                for p in listed]
        out.append("")
    # One command for both architectures: the file names end in the machine's own name for it.
    if appimage:
        name = re.sub(r"(x86_64|aarch64)\.AppImage$", "$(uname -m).AppImage", appimage)
        out += ["**AppImage**", "", "```bash", f"chmod +x {name}", f"./{name}", "```", ""]
    if deb:
        name = re.sub(r"(amd64|arm64)\.deb$", "$(dpkg --print-architecture).deb", deb)
        out += ["**Debian package**", "", "```bash", f"sudo apt install ./{name}", "```", ""]
    if rpm:
        name = re.sub(r"(x86_64|aarch64)\.rpm$", "$(uname -m).rpm", rpm)
        out += ["**Fedora package**", "", "```bash", f"sudo dnf install ./{name}", "```", ""]
    if ppa or copr:
        out += ["**With automatic updates**", ""]
        if ppa:
            out += ["Ubuntu and derivatives:", "", "```bash", f"sudo add-apt-repository ppa:{ppa}",
                    "sudo apt install zenolith", "```", ""]
        if copr:
            out += ["Fedora:", "", "```bash", f"sudo dnf copr enable {copr}", "sudo dnf install zenolith", "```", ""]
    if source:
        out += [f"To build it yourself, follow the [build instructions]({base}#readme).", ""]
    sums_file = next((p for p in files if p.name == "SHA256SUMS"), None)
    if sums_file:
        out += ["<details><summary>SHA-256 checksums</summary>", "", "```",
                sums_file.read_text().strip(), "```", "", "</details>", ""]
    if not (appimage or deb or rpm or source):
        out += [f"Download the files from the [release page]({releases}/tag/{tag}).", ""]

    def changes(items: list[Entry], heading: str) -> list[str]:
        lines = []
        for kind, (name_en, _) in TYPES.items():
            of_kind = [e for e in items if e.type == kind]
            if not of_kind:
                continue
            lines += [f"{heading} {name_en}", ""]
            for e in of_kind:
                link = f" · [`{e.commit}`]({base}/commit/{e.commit})" if nightly and e.commit else ""
                lines += [f"- **{e.title_en}**{link}  ", f"  {e.text_en}"]
            lines.append("")
        return lines

    if new_entries is None:
        out += ["## What's new", ""]
        out += changes(entries, "###") if entries else ["No user-visible changes.", ""]
    else:
        previous = f"[{since}]({releases}/tag/{since})"
        out += ["## What's new", ""]
        if new_entries:
            out += [f"Changes since the previous nightly build, {previous}:", ""]
            out += changes(new_entries, "###")
        else:
            out += [f"No user-visible changes since the previous nightly build, {previous}.", ""]
        # The commits since the previous build without a changelog entry (builds, packages, tests):
        # open when there is nothing else to show, folded otherwise.
        described = {e.commit for e in new_entries}
        commits = [(short, title) for short, title in commit_titles(f"{since.rsplit('-', 1)[-1]}..{sha}")
                   if short not in described]
        if commits:
            lines = []
            for short, title in commits:
                title = re.sub(r"\(#(\d+)\)$", lambda m: f"([#{m.group(1)}]({base}/pull/{m.group(1)}))", title)
                lines.append(f"- {title} · [`{short}`]({base}/commit/{short})")
            if new_entries:
                out += [f"<details><summary>Other changes ({len(commits)})</summary>", "", *lines, "",
                        "</details>", ""]
            else:
                out += ["### Other changes", "", *lines, ""]
        if entries:
            out += [f"<details><summary>All changes since the last release ({len(entries)})</summary>", ""]
            out += changes(entries, "####")
            out += ["</details>", ""]

    return "\n".join(out)


def summary(title: str, url: str, version: str, repo: str, sha: str, dist: Path) -> str:
    """Short Markdown for the build summary in GitHub Actions: what came out of the build. The
    release page itself has the install instructions and the changes."""
    sums = {}
    sums_file = dist / "SHA256SUMS"
    if sums_file.is_file():
        for line in sums_file.read_text().splitlines():
            digest, _, name = line.partition("  ")
            sums[name.strip()] = digest
    files = sorted(p for p in dist.iterdir() if p.is_file() and p.name != "SHA256SUMS")
    out = [f"### {title}", "",
           f"[Release page]({url}) · version `{version}` · "
           f"commit [`{sha[:COMMIT_ID_LENGTH]}`](https://github.com/{repo}/commit/{sha})", ""]
    if files:
        out += ["| File | Size | SHA-256 |", "|---|---|---|"]
        out += [f"| `{p.name}` | {human_size(p.stat().st_size)} | `{sums.get(p.name, '')}` |" for p in files]
        out.append("")
    return "\n".join(out)


def next_version() -> str:
    result = subprocess.run([sys.executable, str(ROOT / "tools/scripts/version.py"), "next"],
                            capture_output=True, text=True)
    if result.returncode != 0:
        raise SystemExit(result.stderr.strip() or result.stdout.strip())
    return result.stdout.strip()


def release(version: str, date: str) -> None:
    if not VERSION.match(version):
        raise SystemExit("version must be YEAR.MONTH.NUMBER")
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
    print(f'now commit it on release/{version}, open a pull request and merge it before any other;')
    print(f'then start the Release workflow on main')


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
    if cmd == "page" and rest and "--repo" in rest and "--sha" in rest:
        dist = opt("--dist", None)
        print(page(rest[0], opt("--repo", ""), opt("--sha", ""), Path(dist) if dist else None,
                   opt("--release-repo", ""), opt("--tag", ""), opt("--ppa", ""), opt("--copr", ""),
                   opt("--since", "")))
        return 0
    if cmd == "summary" and rest and all(name in rest for name in ("--url", "--version", "--repo", "--sha", "--dist")):
        print(summary(rest[0], opt("--url", ""), opt("--version", ""), opt("--repo", ""), opt("--sha", ""),
                      Path(opt("--dist", ""))))
        return 0
    if cmd == "notes" and rest:
        print(notes(rest[0], opt("--lang", "en")))
        return 0
    if cmd == "commits" and rest:
        write_commits(Path(rest[0]))
        return 0
    if cmd == "release":
        release(next_version(), dt.datetime.now(dt.timezone.utc).date().isoformat())
        return 0
    print(__doc__)
    return 2


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
