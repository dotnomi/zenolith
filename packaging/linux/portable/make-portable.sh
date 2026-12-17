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

exe_name=$(sed -n 's/^ZEN_EXECUTABLE_NAME:INTERNAL=//p' "$build/CMakeCache.txt")
[[ -n "$exe_name" ]] || exe_name=$(basename "$(find "$build/src/app" -maxdepth 1 -type f -executable | head -1)")
version=$(sed -n 's/.*kVersion = "\(.*\)";/\1/p' "$(find "$build" -name BuildInfo.h | head -1)")
name=$(sed -n 's/.*kProjectName = "\(.*\)";/\1/p' "$(find "$build" -name BuildInfo.h | head -1)")
arch=$(uname -m)

stage=$(mktemp -d)
trap 'rm -rf "$stage"' EXIT
mkdir -p "$stage/bin" "$stage/lib" "$stage/plugins"
install -m755 "$build/src/app/$exe_name" "$stage/bin/$exe_name"
strip --strip-unneeded "$stage/bin/$exe_name"

qt_plugins=$(qtpaths6 --query QT_INSTALL_PLUGINS 2>/dev/null || echo /usr/lib/x86_64-linux-gnu/qt6/plugins)
for group in platforms xcbglintegrations wayland-shell-integration wayland-decoration-client \
             wayland-graphics-integration-client platformthemes platforminputcontexts iconengines imageformats; do
    [[ -d "$qt_plugins/$group" ]] || continue
    mkdir -p "$stage/plugins/$group"
    for plugin in "$qt_plugins/$group"/*.so; do
        case "$group/$(basename "$plugin")" in
            # Desktop platforms only (+ offscreen for tests); no plugins that need extra Qt modules.
            platforms/libqxcb.so|platforms/libqwayland-*.so|platforms/libqoffscreen.so) ;;
            platforms/*) continue ;;
            imageformats/libqsvg.so|iconengines/libqsvgicon.so) continue ;;
        esac
        install -m644 "$plugin" "$stage/plugins/$group/"
    done
done

# Libraries that must come from the system or are present on every Zorin/Ubuntu desktop.
system_lib() {
    case "$1" in
        linux-vdso.so*|ld-linux*|libc.so*|libm.so*|libdl.so*|libpthread.so*|librt.so*|libresolv.so*) return 0 ;;
        libstdc++.so*|libgcc_s.so*|libgomp.so*) return 0 ;;
        libGL*|libEGL*|libOpenGL*|libgbm*|libdrm*|libvulkan*) return 0 ;;
        libX[A-Za-z0-9]*.so*|libxcb.so*|libxkbcommon*|libwayland-*|libSM.so*|libICE.so*|libuuid*) return 0 ;;
        libfontconfig*|libfreetype*|libexpat*|libharfbuzz*|libgraphite2*|libpng16*|libz.so*|libbz2*|libbrotli*) return 0 ;;
        libglib-*|libgobject-*|libgio-*|libgmodule-*|libdbus-1*|libsystemd*|libudev*|libselinux*|libmount*|libblkid*) return 0 ;;
        libgtk-*|libgdk-*|libgdk_pixbuf*|libpango*|libcairo*|libatk*|libatspi*|libepoxy*|libpixman*|libthai*|libdatrie*|libfribidi*) return 0 ;;
        libcap*|libgcrypt*|libgpg-error*|liblz4*|liblzma*|libzstd*|libmd.so*|libbsd*|libffi*|libpcre2-8*) return 0 ;;
    esac
    return 1
}

# Collect the dependencies of the program and plugins (recursively via ldd).
mapfile -t objects < <(find "$stage/bin" "$stage/plugins" -type f)
declare -A seen=()
while ((${#objects[@]})); do
    obj=${objects[-1]}
    unset 'objects[-1]'
    while read -r lib path; do
        [[ -n "$path" && -f "$path" ]] || continue
        system_lib "$lib" && continue
        [[ -n "${seen[$lib]:-}" ]] && continue
        seen[$lib]=1
        cp -L "$path" "$stage/lib/$lib"
        chmod 644 "$stage/lib/$lib"
        objects+=("$stage/lib/$lib")
    done < <(ldd "$obj" 2>/dev/null | awk '/=>/ {print $1, $3}')
done

install -m644 "$root/LICENSE" "$stage/LICENSE"
cat > "$stage/README.txt" <<TXT
$name $version – portable build for Linux ($arch)
Built on $(date -u +%Y-%m-%d) from $(git -C "$root" rev-parse --short HEAD 2>/dev/null || echo unknown)$(git -C "$root" diff --quiet 2>/dev/null || echo ' (with uncommitted changes)').
Contains Qt $(qtpaths6 --qt-version 2>/dev/null || echo 6) and libraries under their respective licenses (LGPL-3.0 and others).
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
