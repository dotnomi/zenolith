#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Version number of Zenolith: YEAR.MONTH.NUMBER, e.g. 2026.12.137.

YEAR.MONTH is the month of the commit (UTC), NUMBER the count of commits up to it, so the number
keeps rising and every checkout gives the same version. Source tarballs have no Git history: they
carry the version in the file VERSION instead (packages.yml, build-deb.sh).

    version.py              version of HEAD (or of the VERSION file)
    version.py next         version that the next commit will have (for the release commit)
"""
from __future__ import annotations

import datetime as dt
import re
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
PATTERN = re.compile(r"^\d{4}\.(?:[1-9]|1[0-2])\.\d+$")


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
    file = ROOT / "VERSION"
    if file.exists():
        version = file.read_text(encoding="utf-8").strip()
        if PATTERN.match(version):
            return version
        raise SystemExit(f"VERSION contains no valid version: {version!r}")
    if shallow == "true":
        raise SystemExit("shallow Git clone: the version needs the full history (fetch-depth: 0)")
    raise SystemExit("no Git history and no VERSION file: the version cannot be determined")


def following() -> str:
    count = git("rev-list", "--count", "HEAD")
    if not count:
        raise SystemExit("the next version needs the Git history")
    return format_version(dt.datetime.now(dt.timezone.utc), int(count) + 1)


def main(argv: list[str]) -> int:
    if not argv:
        print(current())
        return 0
    if argv == ["next"]:
        print(following())
        return 0
    print(__doc__)
    return 2


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
