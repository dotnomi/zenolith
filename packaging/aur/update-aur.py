#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Generates the AUR packages (PKGBUILD + .SRCINFO).

    packaging/aur/update-aur.py release <version> <SHA-256 of the source tarball> <output>
                                                   → <output>/zenolith/ (stable release)
    packaging/aur/update-aur.py git <output>       → <output>/zenolith-git/ (state of main, like
                                                     the nightly builds; version of this checkout)

Each folder is ready for `git push` to the AUR repository of the same name
(ssh://aur@aur.archlinux.org/<name>.git). ZEN_PACKAGER="Name <email>" adds the maintainer line.
.SRCINFO is written here because makepkg is missing in CI (Ubuntu); content as with
`makepkg --printsrcinfo`.
"""
import re
import sys
import os
import subprocess
from pathlib import Path

here = Path(__file__).resolve().parent
root = here.parents[1]


def homepage() -> str:
    m = re.search(r'set\(ZEN_HOMEPAGE "([^"]+)"\)', (root / "CMakeLists.txt").read_text())
    return m.group(1)


def bash_array(text: str, name: str) -> list[str]:
    m = re.search(rf"^{name}=\((.*?)\)", text, re.M | re.S)
    if not m:
        return []
    return [a or b for a, b in re.findall(r"'([^']*)'|\"([^\"]*)\"", m.group(1))]


def bash_value(text: str, name: str) -> str:
    m = re.search(rf"^{name}=(.*)$", text, re.M)
    return m.group(1).strip("'\"") if m else ""


def srcinfo(text: str) -> str:
    name = bash_value(text, "pkgname")
    ver = bash_value(text, "pkgver")
    rel = bash_value(text, "pkgrel")
    expand = lambda s: s.replace("$pkgname", name).replace("$pkgver", ver)
    lines = [f"pkgbase = {name}", f"\tpkgdesc = {bash_value(text, 'pkgdesc')}",
             f"\tpkgver = {ver}", f"\tpkgrel = {rel}", f"\turl = {bash_value(text, 'url')}"]
    for key in ("arch", "license", "makedepends", "depends", "optdepends", "provides", "conflicts",
                "source", "sha256sums"):
        for item in bash_array(text, key):
            lines.append(f"\t{key} = {expand(item)}")
    lines += ["", f"pkgname = {name}", ""]
    return "\n".join(lines)


def git_pkgver() -> str:
    """<release>+nightly.<n>.<commit> → <release>.r<n>.g<commit>, as pkgver() in PKGBUILD-git."""
    nightly = subprocess.run([sys.executable, str(root / "tools/scripts/version.py"), "nightly"],
                             capture_output=True, text=True, check=True).stdout.strip()
    return re.sub(r"\+nightly\.(\d+)\.([0-9a-f]+)$", r".r\1.g\2", nightly)


def write(template: str, name: str, out: Path, values: dict[str, str]) -> None:
    text = (here / template).read_text()
    for key, value in values.items():
        text = text.replace(f"@{key}@", value)
    packager = os.environ.get("ZEN_PACKAGER", "").strip()
    if "@" in packager:  # "Name <email>"; empty variables in CI give " <>"
        lines = text.split("\n")
        lines.insert(1, f"# Maintainer: {packager}")
        text = "\n".join(lines)
    target = out / name
    target.mkdir(parents=True, exist_ok=True)
    (target / "PKGBUILD").write_text(text)
    (target / ".SRCINFO").write_text(srcinfo(text))
    print(target)


def main() -> int:
    args = sys.argv[1:]
    if len(args) == 4 and args[0] == "release":
        version, sha, out = args[1], args[2], Path(args[3])
        if not re.fullmatch(r"\d+\.\d+\.\d+", version) or not re.fullmatch(r"[0-9a-f]{64}", sha):
            print("Version must be YEAR.MONTH.NUMBER, checksum 64 hex characters", file=sys.stderr)
            return 2
        write("PKGBUILD.in", "zenolith", out, {"VERSION": version, "SHA256": sha, "HOMEPAGE": homepage()})
        return 0
    if len(args) == 2 and args[0] == "git":
        write("PKGBUILD-git.in", "zenolith-git", Path(args[1]), {"VERSION": git_pkgver(), "HOMEPAGE": homepage()})
        return 0
    print(__doc__, file=sys.stderr)
    return 2


if __name__ == "__main__":
    sys.exit(main())
