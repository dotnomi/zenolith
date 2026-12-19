#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Pushes a package folder from packaging/aur/update-aur.py to its AUR repository (CI: nightly and
# release workflows). Does nothing if the PKGBUILD did not change; the first push creates the
# package on the AUR.
#
#   tools/scripts/upload-aur.sh <folder> <commit message>
#
# Environment:
#   AUR_SSH_PRIVATE_KEY  private key of an SSH key registered on aur.archlinux.org
set -euo pipefail

folder=${1:?package folder, e.g. aur/zenolith-git}
message=${2:?commit message}
: "${AUR_SSH_PRIVATE_KEY:?SSH key missing}"
name=$(basename "$folder")

work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
install -m 600 /dev/null "$work/key"
printf '%s\n' "$AUR_SSH_PRIVATE_KEY" > "$work/key"
# Host key of aur.archlinux.org (ed25519); fingerprint SHA256:RFzBCUItH9LZS0cKB5UE6ceAYhBD5C8GeOBip8Z11+4
# as published on https://aur.archlinux.org/
echo 'aur.archlinux.org ssh-ed25519 AAAAC3NzaC1lZDI1NTE5AAAAIEuBKrPzbawxA/k2g6NcyV5jmqwJ2s+zpgZGZ7tpLIcN' > "$work/known_hosts"
export GIT_SSH_COMMAND="ssh -i $work/key -o IdentitiesOnly=yes -o UserKnownHostsFile=$work/known_hosts -o StrictHostKeyChecking=yes"

git clone --quiet "ssh://aur@aur.archlinux.org/$name.git" "$work/repo"
cp "$folder/PKGBUILD" "$folder/.SRCINFO" "$work/repo/"
cd "$work/repo"
git add PKGBUILD .SRCINFO
# A new pkgver alone is no reason to push a -git package: makepkg works it out when building.
if [[ $name == *-git ]] && git rev-parse -q --verify HEAD >/dev/null &&
   diff <(git show HEAD:PKGBUILD | grep -v '^pkgver=') <(grep -v '^pkgver=' PKGBUILD) >/dev/null; then
    echo "$name: PKGBUILD unchanged, nothing to push"
    exit 0
fi
if git diff --cached --quiet; then
    echo "$name: nothing to push"
    exit 0
fi
git -c user.name="${AUR_AUTHOR_NAME:-Zenolith CI}" -c user.email="${AUR_AUTHOR_EMAIL:-ci@zenolith.invalid}" \
    commit --quiet -m "$message"
git push --quiet origin HEAD:master
echo "$name: pushed"
