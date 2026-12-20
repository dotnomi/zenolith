#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Source packages for the Launchpad PPA, one per supported Ubuntu series.
#
#   packaging/debian/build-ppa-sources.sh [output]     (default: build/ppa)
#
# The series are all Ubuntu versions from 24.04 on that Launchpad lists as supported or current;
# ZEN_PPA_SERIES="noble resolute" picks them by hand. All packages share one upstream tarball.
# The packages are unsigned; tools/scripts/upload-ppa.sh signs and uploads them.
set -euo pipefail

root=$(cd "$(dirname "$0")/../.." && pwd)
out=${1:-"$root/build/ppa"}
mkdir -p "$out"

series=${ZEN_PPA_SERIES:-}
if [[ -z $series ]]; then
    series=$(curl -fsSL https://api.launchpad.net/devel/ubuntu/series | python3 -c '
import json, sys
wanted = ("Supported", "Current Stable Release")
for entry in json.load(sys.stdin)["entries"]:
    major, minor = (int(part) for part in entry["version"].split("."))
    if entry["status"] in wanted and (major, minor) >= (24, 4):
        print(entry["name"])
')
fi
[[ -n $series ]] || { echo "No Ubuntu series found" >&2; exit 1; }
echo "Ubuntu series:" $series

for name in $series; do
    "$root/packaging/debian/build-deb.sh" source "$name" "$out" >/dev/null
done
ls -1 "$out"
