#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Places a program together with its Qt plugins and all libraries that are not part of a standard
# Linux desktop into one directory (common base for the portable file and the AppImage).
#
#   stage-qt-app.sh <program> <target directory> [notices folder, relative to the target]
#
# Result: <target>/bin/<program>, <target>/lib/*.so*, <target>/plugins/<group>/*.so and in the
# notices folder (default: licenses) the license texts of every bundled library with a list of
# their packages, versions and where their source code is (THIRD-PARTY-NOTICES.txt).
# Graphics drivers, glibc, X11/Wayland, Fontconfig, GLib, D-Bus etc. deliberately come from the
# system (they must match the machine).
set -euo pipefail

exe=$1
stage=$2
notices_dir=${3:-licenses}
here=$(cd "$(dirname "$0")" && pwd)
sources=() # original files of everything bundled, for the license notices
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
        sources+=("$plugin")
    done
done

# Qt's own German texts (file dialog, prompts); Zenolith looks for them in ../share/qt6/translations
qt_translations=$(qtpaths6 --query QT_INSTALL_TRANSLATIONS 2>/dev/null || echo /usr/share/qt6/translations)
if [[ -f "$qt_translations/qtbase_de.qm" ]]; then
    mkdir -p "$stage/share/qt6/translations"
    install -m644 "$qt_translations/qtbase_de.qm" "$stage/share/qt6/translations/"
    sources+=("$qt_translations/qtbase_de.qm")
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
                install -m644 "$plugin" "$stage/lib/heif-plugins/"
                sources+=("$plugin") ;;
        esac
    done
fi

# Collect the dependencies of the program and plugins: the direct ones (NEEDED) of every object,
# found where ldd resolves them, then theirs. ldd alone lists the whole tree, which would also
# bring the dependencies of the replaced libproxy.
# libproxy (pulled in by Qt Network) is replaced by a small library of our own that hands over to
# the system's libproxy, or reads the proxy environment variables: the real one would bring curl,
# GnuTLS, libssh, LDAP, Kerberos and a JavaScript engine (proxy-shim.c).
build_proxy_shim() { # <target file>
    local map
    map=$(mktemp)
    printf 'LIBPROXY_0.4.16 {\n  global: px_proxy_factory_new; px_proxy_factory_get_proxies; px_proxy_factory_free;\n  local: *;\n};\n' >"$map"
    cc -O2 -s -Wall -Wextra -Werror -shared -fPIC -Wl,-soname,libproxy.so.1 -Wl,--version-script="$map" \
        -o "$1" "$here/proxy-shim.c" -ldl
    rm -f "$map"
}

mapfile -t objects < <(find "$stage/bin" "$stage/plugins" "$stage/lib/heif-plugins" -type f 2>/dev/null)
declare -A seen=()
while ((${#objects[@]})); do
    obj=${objects[-1]}
    unset 'objects[-1]'
    declare -A resolved=()
    while read -r lib path; do
        resolved[$lib]=$path
    done < <(ldd "$obj" 2>/dev/null | awk '/=>/ {print $1, $3}')
    while read -r lib; do
        path=${resolved[$lib]:-}
        [[ -n "$path" && -f "$path" ]] || continue
        system_lib "$lib" && continue
        [[ -n "${seen[$lib]:-}" ]] && continue
        seen[$lib]=1
        if [[ $lib == libproxy.so.1 ]]; then
            build_proxy_shim "$stage/lib/$lib"
            continue
        fi
        cp -L "$path" "$stage/lib/$lib"
        chmod 644 "$stage/lib/$lib"
        # Libraries of the build itself (libzenolith-plugin) are covered by LICENSE.
        [[ $lib == libzenolith-* ]] || sources+=("$path")
        objects+=("$stage/lib/$lib")
    done < <(readelf -d "$obj" 2>/dev/null | sed -n 's/.*(NEEDED).*\[\(.*\)\]/\1/p')
    unset resolved
done

# License texts of the bundled libraries, as their licenses require for binary copies, and where
# their source code is (for the (L)GPL ones). The packages of the build system know both.
notices="$stage/$notices_dir"
mkdir -p "$notices"
index="$notices/THIRD-PARTY-NOTICES.txt"
{
    echo "Third-party software in this build"
    echo "=================================="
    echo
    echo "Besides its own code (GPL-3.0-or-later, see LICENSE), this build contains the following"
    echo "libraries and files from the packages of the distribution it was built on. Each is"
    echo "distributed under its own license; the full texts are in the files listed next to them."
    echo "The source code of every package is available at the address given for it."
    echo
} >"$index"
declare -A noted=() heading=() files=()
order=()
missing=0
for file in "${sources[@]}"; do
    real=$(readlink -f "$file")
    entry=""
    if command -v dpkg-query >/dev/null; then
        pkg=""
        for candidate in "$file" "$real" "${real#/usr}" "/usr$real"; do
            pkg=$(dpkg-query -S "$candidate" 2>/dev/null | head -1 | sed 's/: .*//') && [[ -n "$pkg" ]] && break
        done
        if [[ -n "$pkg" ]]; then
            src=$(dpkg-query -W -f='${source:Package}\n' "$pkg" 2>/dev/null | head -1)
            ver=$(dpkg-query -W -f='${source:Version}\n' "$pkg" 2>/dev/null | head -1)
            distro=$(. /etc/os-release && echo "${ID:-} ${ID_LIKE:-}")
            url="https://snapshot.debian.org/package/$src/$ver/"
            [[ " $distro " == *" ubuntu "* ]] && url="https://launchpad.net/ubuntu/+source/$src/$ver"
            if [[ -z "${noted[$src]:-}" && -f "/usr/share/doc/${pkg%%:*}/copyright" ]]; then
                install -m644 "/usr/share/doc/${pkg%%:*}/copyright" "$notices/$src.txt"
            fi
            entry="$src $ver|$url|$src.txt"
        fi
    elif command -v rpm >/dev/null; then
        info=$(rpm -qf --qf '%{SOURCERPM}|%{NAME}\n' "$real" 2>/dev/null | head -1) || info=""
        if [[ -n "$info" && $info != *"not owned"* ]]; then
            src=${info%%|*}
            pkg=${info#*|}
            src=${src%.src.rpm}
            if [[ -z "${noted[$src]:-}" ]]; then
                rpm -qL "$pkg" 2>/dev/null | while read -r license; do
                    [[ -f "$license" ]] && { echo "== $license"; cat "$license"; echo; }
                done >"$notices/$src.txt"
            fi
            entry="$src|source package $src.src.rpm of the distribution|$src.txt"
        fi
    fi
    if [[ -z "$entry" ]]; then
        echo "No package found for $file: its license is missing from the notices" >&2
        missing=1
        continue
    fi
    IFS='|' read -r name source text <<<"$entry"
    key=${name%% *}
    if [[ -z "${noted[$key]:-}" ]]; then
        noted[$key]=1
        order+=("$key")
        heading[$key]="$name"$'\n'"  License: $text"$'\n'"  Source:  $source"
    fi
    files[$key]+=" $(basename "$file")"
done
for key in "${order[@]}"; do
    printf '%s\n  Files:  %s\n\n' "${heading[$key]}" "${files[$key]}" >>"$index"
done
((missing == 0)) || echo "Some bundled files have no license notice (see above)" >&2
