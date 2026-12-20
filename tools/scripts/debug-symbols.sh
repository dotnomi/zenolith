#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Collects the debug symbols of a build as <build id>.debug, the name tools/scripts/symbolize.py
# looks for: the build ID is in every crash report ("build-id:").
#
#   tools/scripts/debug-symbols.sh <output directory> <file>…
#
# A file is a program with debug information (it is copied without the code), an Ubuntu debug
# package (.ddeb) or a Fedora debuginfo package (.rpm).
set -euo pipefail
export LC_ALL=C # readelf output in English

out=${1:?output directory}
shift
mkdir -p "$out"
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT

build_id() { readelf -n "$1" | awk '/Build ID:/ { print $3; exit }'; }

# Debug files of a package below usr/lib/debug/.build-id/<2 hex>/<rest>.debug
from_tree() {
    local found=0
    while IFS= read -r -d '' file; do
        local id
        id=$(basename "$(dirname "$file")")$(basename "$file" .debug)
        cp -L "$file" "$out/$id.debug"
        echo "$id.debug  ← $(basename "$2")"
        found=1
    done < <(find "$1/usr/lib/debug/.build-id" -name '*.debug' -print0 2>/dev/null)
    [[ $found == 1 ]] || { echo "No debug files in $2" >&2; exit 1; }
}

for file in "$@"; do
    file=$(realpath "$file")
    rm -rf "${work:?}"/*
    case $file in
        *.ddeb) dpkg-deb -x "$file" "$work" && from_tree "$work" "$file" ;;
        *.rpm) (cd "$work" && rpm2cpio "$file" | cpio -idm --quiet) && from_tree "$work" "$file" ;;
        *)
            id=$(build_id "$file")
            [[ -n $id ]] || { echo "$file has no build ID" >&2; exit 1; }
            readelf -S "$file" | grep -q '\.debug_info' || { echo "$file has no debug information" >&2; exit 1; }
            objcopy --only-keep-debug --compress-debug-sections=zlib "$file" "$out/$id.debug"
            echo "$id.debug  ← $(basename "$file")"
            ;;
    esac
done
