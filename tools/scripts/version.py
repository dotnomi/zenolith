#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Version number of Zenolith: YEAR.MONTH.NUMBER, e.g. 2026.12.137.

YEAR.MONTH is the month of the commit (UTC), NUMBER the count of commits up to it, so the number
keeps rising and every checkout gives the same version. Source tarballs have no Git history: they
carry the version in the file VERSION instead (packages.yml, build-deb.sh).

Nightly builds are a state of main, not a step towards a version: they are named after their
commit (nightly-7054c3d). Their full version, shown in the program and used by packages, is
<last release>+nightly.<commits since it>.<commit>, e.g. 2026.12.24+nightly.7.7054c3d ("0" before
the first release). For apt it sorts after that release, before the next one, and by time
between nightly builds.

    version.py              version of HEAD (or of the VERSION file)
    version.py next         version that the next commit will have (for the release commit)
    version.py nightly      nightly version of HEAD (or of the VERSION file)
"""
from __future__ import annotations

import datetime as dt
import re
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
PATTERN = re.compile(r"^\d{4}\.(?:[1-9]|1[0-2])\.\d+$")
NIGHTLY_PATTERN = re.compile(r"^(?:\d{4}\.(?:[1-9]|1[0-2])\.\d+|0)\+nightly\.\d+\.[0-9a-f]{7}$")
COMMIT_ID_LENGTH = 7


def git(*args: str) -> str | None:
    try:
        result = subprocess.run(["git", "-C", str(ROOT), *args], capture_output=True, text=True, check=True)
    except (OSError, subprocess.CalledProcessError):
        return None
    return result.stdout.strip()


def format_version(when: dt.datetime, number: int) -> str:
    return f"{when.year}.{when.month}.{number}"


def current() -> str:
    count = git("rev-list", "--count", "HEAD")
    stamp = git("log", "-1", "--format=%ct", "HEAD")
    shallow = git("rev-parse", "--is-shallow-repository")
    if count and stamp and shallow == "false":
        when = dt.datetime.fromtimestamp(int(stamp), dt.timezone.utc)
        return format_version(when, int(count))
    return from_file(PATTERN, shallow)


def from_file(pattern: re.Pattern[str], shallow: str | None) -> str:
    file = ROOT / "VERSION"
    if file.exists():
        version = file.read_text(encoding="utf-8").strip()
        if pattern.match(version):
            return version
        raise SystemExit(f"VERSION contains no valid version: {version!r}")
    if shallow == "true":
        raise SystemExit("shallow Git clone: the version needs the full history (fetch-depth: 0)")
    raise SystemExit("no Git history and no VERSION file: the version cannot be determined")


def nightly() -> str:
    commit = git("rev-parse", "HEAD")
    shallow = git("rev-parse", "--is-shallow-repository")
    if not commit or shallow != "false":
        return from_file(NIGHTLY_PATTERN, shallow)
    tag = git("describe", "--tags", "--match", "v[0-9]*", "--abbrev=0", "HEAD")
    if tag and PATTERN.match(tag[1:]):
        base, since = tag[1:], git("rev-list", "--count", f"{tag}..HEAD")
    else:
        base, since = "0", git("rev-list", "--count", "HEAD")
    return f"{base}+nightly.{since}.{commit[:COMMIT_ID_LENGTH]}"


def following() -> str:
    count = git("rev-list", "--count", "HEAD")
    if not count:
        raise SystemExit("the next version needs the Git history")
    return format_version(dt.datetime.now(dt.timezone.utc), int(count) + 1)


def main(argv: list[str]) -> int:
    if not argv:
        print(current())
        return 0
    if argv == ["nightly"]:
        print(nightly())
        return 0
    if argv == ["next"]:
        print(following())
        return 0
    print(__doc__)
    return 2


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
