#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Generates the AUR packages (PKGBUILD + .SRCINFO) for a version.

    packaging/aur/update-aur.py <version> <SHA-256 of the source tarball> <output>

Result: <output>/zenolith/ and <output>/zenolith-git/, each ready for
`git push` to the AUR repository of the same name (ssh://aur@aur.archlinux.org/<name>.git).
.SRCINFO is written here because makepkg is missing in CI (Ubuntu); content as with
`makepkg --printsrcinfo`.
"""
import re
import sys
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


def main() -> int:
    if len(sys.argv) != 4:
        print(__doc__, file=sys.stderr)
        return 2
    version, sha, out = sys.argv[1], sys.argv[2], Path(sys.argv[3])
    if not re.fullmatch(r"\d+\.\d+\.\d+", version) or not re.fullmatch(r"[0-9a-f]{64}", sha):
        print("Version must be YEAR.MONTH.NUMBER, checksum 64 hex characters", file=sys.stderr)
        return 2
    for template, name in (("PKGBUILD.in", "zenolith"), ("PKGBUILD-git.in", "zenolith-git")):
        text = (here / template).read_text()
        text = text.replace("@VERSION@", version).replace("@SHA256@", sha).replace("@HOMEPAGE@", homepage())
        target = out / name
        target.mkdir(parents=True, exist_ok=True)
        (target / "PKGBUILD").write_text(text)
        (target / ".SRCINFO").write_text(srcinfo(text))
        print(target)
    return 0


if __name__ == "__main__":
    sys.exit(main())
