#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Uploads the RPM source package from packaging/rpm/build-srpm.sh to a Fedora COPR project, which
# builds it for every Fedora version enabled there (CI: nightly and release workflows).
#
#   tools/scripts/upload-copr.sh <owner/project> <folder with *.src.rpm>
#
# Needs copr-cli. Environment:
#   COPR_CONFIG  content of ~/.config/copr from https://copr.fedorainfracloud.org/api/
set -euo pipefail

project=${1:?owner/project, e.g. dotnomi/zenolith-nightly}
folder=${2:?folder with the source package}
: "${COPR_CONFIG:?COPR configuration missing}"

config=$(mktemp)
trap 'rm -f "$config"' EXIT
printf '%s\n' "$COPR_CONFIG" > "$config"

shopt -s nullglob
srpms=("$folder"/*.src.rpm)
[[ ${#srpms[@]} -eq 1 ]] || { echo "Expected one source package in $folder" >&2; exit 1; }
# COPR builds on its own; the result shows on the project page.
copr-cli --config "$config" build --nowait "$project" "${srpms[0]}"
