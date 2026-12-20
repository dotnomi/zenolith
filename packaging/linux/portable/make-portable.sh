#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Builds a single portable program file (self-extracting, no installation needed).
#
#   packaging/linux/portable/make-portable.sh [output directory]
#
# Result: <output>/<name>-<version>-x86_64 (ELF launcher + appended archive, see launcher.c)
# Bundled are the program, Qt and all libraries that are not part of a standard Linux desktop.
# Graphics drivers, glibc, X11/Wayland, Fontconfig, GLib, D-Bus etc. deliberately come from the
# system (they must match the machine).
set -euo pipefail

root=$(cd "$(dirname "$0")/../../.." && pwd)
out=${1:-"$root/build/portable"}
build="$root/build/release"

cmake --preset release -DZEN_BUILD_TESTS=OFF >/dev/null
cmake --build --preset release

info_h=$(find "$build" -name BuildInfo.h | head -1)
exe_name=$(sed -n 's/.*kTechnicalName = "\(.*\)";/\1/p' "$info_h")
version=$(sed -n 's/.*kVersion = "\(.*\)";/\1/p' "$(find "$build" -name BuildInfo.h | head -1)")
name=$(sed -n 's/.*kProjectName = "\(.*\)";/\1/p' "$(find "$build" -name BuildInfo.h | head -1)")
arch=$(uname -m)

stage=$(mktemp -d)
trap 'rm -rf "$stage"' EXIT
"$root/packaging/linux/bundle/stage-qt-app.sh" "$build/src/app/$exe_name" "$stage"

install -m644 "$root/LICENSE" "$stage/LICENSE"
cat > "$stage/README.txt" <<TXT
$name $version – portable build for Linux ($arch)
Built on $(date -u +%Y-%m-%d) from $(git -C "$root" rev-parse --short HEAD 2>/dev/null || echo unknown)$(git -C "$root" diff --quiet 2>/dev/null || echo ' (with uncommitted changes)').
Contains Qt $(qtpaths6 --qt-version 2>/dev/null || echo 6) and other libraries under their own licenses:
see licenses/THIRD-PARTY-NOTICES.txt for the list, the license texts and where their source code is.
TXT

payload="$stage.tar.xz"
tar -C "$stage" -cf - . | xz -T0 -9 > "$payload"
sum=$(sha256sum "$payload" | cut -c1-12)

mkdir -p "$out"
# No extension: a normal program that file managers start on double-click.
target="$out/$name-$version-$arch"
rm -f "$out/$name-$version-$arch.run"
cc -O2 -s -Wall -Wextra -Werror -DZEN_EXE="\"$exe_name\"" -DZEN_VERSION="\"$version\"" \
    -o "$target" "$root/packaging/linux/portable/launcher.c"
offset=$(stat -c %s "$target")
length=$(stat -c %s "$payload")
cat "$payload" >> "$target"
python3 - "$target" "$offset" "$length" "$sum" <<'PY'
import struct, sys
path, offset, length, checksum = sys.argv[1], int(sys.argv[2]), int(sys.argv[3]), sys.argv[4]
with open(path, "ab") as f:
    f.write(b"ZENPORT1" + struct.pack("<QQ", offset, length) + checksum.encode()[:23].ljust(24, b"\0"))
PY
rm -f "$payload"
chmod 755 "$target"
echo "$target"
