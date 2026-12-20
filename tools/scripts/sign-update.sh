#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Writes update.json and update.json.sig for the AppImages of a build into <dist> and checks the
# signature against the keys built into the program (tools/scripts/update_manifest.py).
#
#   sign-update.sh <release|nightly> <version> <commit> <owner/repo of the release> <tag> <dist>
#
# The private key comes from the environment variable ZENOLITH_UPDATE_KEY (PEM). Without it the
# build gets no manifest, and installed programs simply see no update.
set -euo pipefail

channel=$1 version=$2 commit=$3 repo=$4 tag=$5 dist=$6
here=$(cd "$(dirname "$0")" && pwd)

if [[ -z "${ZENOLITH_UPDATE_KEY:-}" ]]; then
    echo "::warning::No update manifest: the secret ZENOLITH_UPDATE_KEY is not set, so installed programs will not be offered this build."
    exit 0
fi

python3 "$here/update_manifest.py" create --channel "$channel" --version "$version" --commit "$commit" \
    --repo "$repo" --tag "$tag" --dist "$dist" > "$dist/update.json"

key=$(mktemp)
trap 'rm -f "$key"' EXIT
chmod 600 "$key"
printf '%s\n' "$ZENOLITH_UPDATE_KEY" > "$key"
python3 "$here/update_manifest.py" sign "$dist/update.json" "$key"
rm -f "$key"

# A key that does not belong to the program would make every update fail in the program.
python3 "$here/update_manifest.py" verify "$dist/update.json"
cat "$dist/update.json"
