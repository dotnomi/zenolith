#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Signs the source packages from packaging/debian/build-ppa-sources.sh and uploads them to a
# Launchpad PPA (CI: nightly and release workflows).
#
#   tools/scripts/upload-ppa.sh <owner/ppa> <folder with *_source.changes>
#
# Environment:
#   PPA_GPG_PRIVATE_KEY  ASCII-armored secret key, registered on Launchpad
#   PPA_GPG_PASSPHRASE   its passphrase, if it has one
set -euo pipefail

ppa=${1:?owner/ppa, e.g. dotnomi/zenolith-nightly}
folder=${2:?folder with the source packages}
: "${PPA_GPG_PRIVATE_KEY:?secret key missing}"

export GNUPGHOME
GNUPGHOME=$(mktemp -d)
trap 'rm -rf "$GNUPGHOME"' EXIT
chmod 700 "$GNUPGHOME"
if [[ -n ${PPA_GPG_PASSPHRASE:-} ]]; then
    # debsign calls gpg itself: hand the passphrase over through gpg.conf, without a prompt.
    install -m 600 /dev/null "$GNUPGHOME/passphrase"
    printf '%s' "$PPA_GPG_PASSPHRASE" > "$GNUPGHOME/passphrase"
    printf 'pinentry-mode loopback\npassphrase-file %s\n' "$GNUPGHOME/passphrase" > "$GNUPGHOME/gpg.conf"
fi
gpg --batch --quiet --import <<< "$PPA_GPG_PRIVATE_KEY"
key=$(gpg --batch --list-secret-keys --with-colons | awk -F: '$1 == "fpr" { print $10; exit }')
[[ -n $key ]] || { echo "The secret key could not be imported" >&2; exit 1; }

shopt -s nullglob
changes=("$folder"/*_source.changes)
[[ ${#changes[@]} -gt 0 ]] || { echo "No source packages in $folder" >&2; exit 1; }
for file in "${changes[@]}"; do
    debsign --no-re-sign -k"$key" "$file"
done
# Launchpad's upload server fails now and then ("550 internal server error"): try again a few times.
# -u: debsign has just signed the files; dput's own check of them only reports errors here.
for file in "${changes[@]}"; do
    for attempt in 1 2 3 4; do
        dput -u "ppa:$ppa" "$file" && continue 2
        [[ $attempt == 4 ]] && { echo "Upload of $(basename "$file") failed" >&2; exit 1; }
        echo "Upload failed, trying again in $((attempt * 30)) s" >&2
        sleep $((attempt * 30))
    done
done
