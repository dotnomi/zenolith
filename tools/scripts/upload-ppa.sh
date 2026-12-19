#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Signs the source packages from packaging/debian/build-ppa-sources.sh and uploads them to a
# Launchpad PPA (CI: nightly and release workflows).
#
#   tools/scripts/upload-ppa.sh <owner/ppa> <folder with *_source.changes>
#
# Environment:
#   PPA_GPG_PRIVATE_KEY  ASCII-armored secret key without passphrase, registered on Launchpad
set -euo pipefail

ppa=${1:?owner/ppa, e.g. dotnomi/zenolith-nightly}
folder=${2:?folder with the source packages}
: "${PPA_GPG_PRIVATE_KEY:?secret key missing}"

export GNUPGHOME
GNUPGHOME=$(mktemp -d)
trap 'rm -rf "$GNUPGHOME"' EXIT
chmod 700 "$GNUPGHOME"
gpg --batch --quiet --import <<< "$PPA_GPG_PRIVATE_KEY"
key=$(gpg --batch --list-secret-keys --with-colons | awk -F: '$1 == "fpr" { print $10; exit }')
[[ -n $key ]] || { echo "The secret key could not be imported" >&2; exit 1; }

shopt -s nullglob
changes=("$folder"/*_source.changes)
[[ ${#changes[@]} -gt 0 ]] || { echo "No source packages in $folder" >&2; exit 1; }
for file in "${changes[@]}"; do
    debsign --no-re-sign -k"$key" "$file"
done
for file in "${changes[@]}"; do
    dput "ppa:$ppa" "$file"
done
