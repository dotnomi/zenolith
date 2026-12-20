#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Places a program together with its Qt plugins and all libraries that are not part of a standard
# Linux desktop into one directory (common base for the portable file and the AppImage).
#
#   stage-qt-app.sh <program> <target directory>
#
# Result: <target>/bin/<program>, <target>/lib/*.so*, <target>/plugins/<group>/*.so
# Graphics drivers, glibc, X11/Wayland, Fontconfig, GLib, D-Bus etc. deliberately come from the
# system (they must match the machine).
set -euo pipefail

exe=$1
stage=$2
mkdir -p "$stage/bin" "$stage/lib" "$stage/plugins"
target="$stage/bin/$(basename "$exe")"
[[ "$(readlink -f "$exe")" == "$(readlink -f "$target")" ]] || install -m755 "$exe" "$target"
strip --strip-unneeded "$stage/bin/$(basename "$exe")"

qt_plugins=$(qtpaths6 --query QT_INSTALL_PLUGINS 2>/dev/null || echo "/usr/lib/$(gcc -dumpmachine)/qt6/plugins")
for group in platforms xcbglintegrations wayland-shell-integration wayland-decoration-client \
             wayland-graphics-integration-client platformthemes platforminputcontexts iconengines imageformats tls; do
    [[ -d "$qt_plugins/$group" ]] || continue
    mkdir -p "$stage/plugins/$group"
    for plugin in "$qt_plugins/$group"/*.so; do
        [[ -e "$plugin" ]] || continue
        case "$group/$(basename "$plugin")" in
            # Desktop platforms only (+ offscreen for tests); no plugins that need extra Qt modules.
            platforms/libqxcb.so|platforms/libqwayland-*.so|platforms/libqoffscreen.so) ;;
            platforms/*) continue ;;
            imageformats/libqsvg.so|iconengines/libqsvgicon.so) continue ;;
            # HTTPS for the update check: OpenSSL of the system (loaded at runtime, every desktop has it)
            tls/libqopensslbackend.so) ;;
            tls/*) continue ;;
        esac
        install -m644 "$plugin" "$stage/plugins/$group/"
    done
done

# Qt's own German texts (file dialog, prompts); Zenolith looks for them in ../share/qt6/translations
qt_translations=$(qtpaths6 --query QT_INSTALL_TRANSLATIONS 2>/dev/null || echo /usr/share/qt6/translations)
if [[ -f "$qt_translations/qtbase_de.qm" ]]; then
    mkdir -p "$stage/share/qt6/translations"
    install -m644 "$qt_translations/qtbase_de.qm" "$stage/share/qt6/translations/"
fi

# Libraries that must come from the system or are present on every common desktop.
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
        # OpenSSL 3 of the system: its own certificate store and configuration
        libssl.so.3|libcrypto.so.3) return 0 ;;
    esac
    return 1
}

# Codec plugins of libheif (HEIC/AVIF); Zenolith points libheif to lib/heif-plugins. Only the
# royalty-free ones (AV1, JPEG): HEVC (libde265, x265, kvazaar, ffmpeg) is patented, so HEIC uses
# the plugins of the system when they are installed (src/io/zen/io/HeifFileType.cpp).
heif_plugins="$(pkg-config --variable=libdir libheif 2>/dev/null)/libheif/plugins"
if [[ -d "$heif_plugins" ]] && ldd "$stage/bin/"* 2>/dev/null | grep -q 'libheif\.so'; then
    mkdir -p "$stage/lib/heif-plugins"
    for plugin in "$heif_plugins"/*.so; do
        case "$(basename "$plugin")" in
            libheif-aomdec.so|libheif-aomenc.so|libheif-dav1d.so|libheif-rav1e.so|libheif-svtenc.so|\
            libheif-jpegdec.so|libheif-jpegenc.so|libheif-openjpeg.so|libheif-openjph.so)
                install -m644 "$plugin" "$stage/lib/heif-plugins/" ;;
        esac
    done
fi

# Collect the dependencies of the program and plugins (recursively via ldd).
mapfile -t objects < <(find "$stage/bin" "$stage/plugins" "$stage/lib/heif-plugins" -type f 2>/dev/null)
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
