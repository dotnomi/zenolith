#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Builds an AppImage (a single file that runs without installation on distributions with at least
# the glibc of the build system; in CI Ubuntu 24.04 → glibc 2.39).
#
#   packaging/linux/appimage/make-appimage.sh [output directory]
#
# Environment:
#   ZEN_BUILD_DIR      finished build directory (otherwise preset "release" without tests)
#   ZEN_VERSION_SUFFIX version suffix for the build (e.g. "-nightly", empty = release)
#   APPIMAGETOOL      path to appimagetool (otherwise from PATH); without the tool only the AppDir remains
#   ZEN_DEBUG_DIR     if set: the debug symbols go there (<build id>.debug, tools/scripts/debug-symbols.sh)
set -euo pipefail

root=$(cd "$(dirname "$0")/../../.." && pwd)
out=${1:-"$root/build/appimage"}

if [[ -n "${ZEN_BUILD_DIR:-}" ]]; then
    build=$ZEN_BUILD_DIR
else
    build="$root/build/release"
    cmake --preset release -DZEN_BUILD_TESTS=OFF ${ZEN_VERSION_SUFFIX+"-DZEN_VERSION_SUFFIX=$ZEN_VERSION_SUFFIX"} >/dev/null
    cmake --build --preset release
fi

info_h=$(find "$build" -name BuildInfo.h | head -1)
version=$(sed -n 's/.*kVersion = "\(.*\)";/\1/p' "$info_h")
name=$(sed -n 's/.*kProjectName = "\(.*\)";/\1/p' "$info_h")
app_id=$(sed -n 's/.*kAppId = "\(.*\)";/\1/p' "$info_h")
arch=$(uname -m)

appdir="$out/$name.AppDir"
rm -rf "$appdir"
mkdir -p "$appdir"
# Program, desktop file, metainfo, MIME type, icon as with a normal installation …
DESTDIR="$appdir" cmake --install "$build" --prefix /usr >/dev/null
exe_name=$(sed -n 's/^Exec=\([^ ]*\).*/\1/p' "$appdir/usr/share/applications/$app_id.desktop")
[[ -x "$appdir/usr/bin/$exe_name" ]] || { echo "Program $exe_name is missing" >&2; exit 1; }
if [[ -n "${ZEN_DEBUG_DIR:-}" ]]; then
    "$root/tools/scripts/debug-symbols.sh" "$ZEN_DEBUG_DIR" "$appdir/usr/bin/$exe_name"
fi
# … plus Qt and the remaining libraries (replaces usr/bin/<program> with the stripped version).
"$root/packaging/linux/bundle/stage-qt-app.sh" "$appdir/usr/bin/$exe_name" "$appdir/usr" "share/licenses/$app_id"
# The thumbnailer (.thumbnailer) refers to an installed program: pointless in the AppImage.
rm -rf "$appdir/usr/share/thumbnailers"
install -Dm644 "$root/LICENSE" "$appdir/usr/share/licenses/$app_id/LICENSE"

ln -s "usr/share/applications/$app_id.desktop" "$appdir/$app_id.desktop"
ln -s "usr/share/icons/hicolor/scalable/apps/$app_id.svg" "$appdir/$app_id.svg"
# .DirIcon should be a PNG: AppImage tools and file managers cannot all read SVG.
if command -v rsvg-convert >/dev/null; then
    rsvg-convert -w 256 -h 256 "$appdir/$app_id.svg" -o "$appdir/.DirIcon"
else
    echo "rsvg-convert not found – .DirIcon stays an SVG" >&2
    ln -s "$app_id.svg" "$appdir/.DirIcon"
fi
cat > "$appdir/AppRun" <<APPRUN
#!/bin/sh
# Starts $name from the AppImage with the bundled Qt plugins and libraries.
here=\$(dirname "\$(readlink -f "\$0")")
export LD_LIBRARY_PATH="\$here/usr/lib\${LD_LIBRARY_PATH:+:\$LD_LIBRARY_PATH}"
export QT_PLUGIN_PATH="\$here/usr/plugins"
export XDG_DATA_DIRS="\$here/usr/share:\${XDG_DATA_DIRS:-/usr/local/share:/usr/share}"
exec "\$here/usr/bin/$exe_name" "\$@"
APPRUN
chmod 755 "$appdir/AppRun"

tool=${APPIMAGETOOL:-$(command -v appimagetool || true)}
if [[ -z "$tool" ]]; then
    echo "appimagetool not found – only the AppDir was created: $appdir" >&2
    exit 0
fi
# Nightly builds are named after their commit in file names: 2026.12.24+nightly.7.7054c3d → nightly-7054c3d
file_version=$version
[[ $version == *+nightly.* ]] && file_version="nightly-${version##*.}"
target="$out/$name-$file_version-$arch.AppImage"
rm -f "$target"
ARCH=$arch VERSION=$version "$tool" --no-appstream "$appdir" "$target" >&2
rm -rf "$appdir"
echo "$target"
