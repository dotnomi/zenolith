#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Check that the installed app icons are recognized by image loaders that sniff the file type.

gdk-pixbuf (used for example by Mission Center) looks for "<svg" only in the first 256 bytes; an
icon with long comments in front of the tag shows up as a generic icon there.
"""
import pathlib
import sys

ROOT = pathlib.Path(__file__).resolve().parents[2]
SNIFF_BYTES = 256


def main() -> int:
    failed = False
    for icon in sorted((ROOT / "packaging/linux/icons").glob("*.svg")):
        if b"<svg" not in icon.read_bytes()[:SNIFF_BYTES]:
            print(f"{icon.relative_to(ROOT)}: <svg> must start within the first {SNIFF_BYTES} bytes")
            failed = True
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
