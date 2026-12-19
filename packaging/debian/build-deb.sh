#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Build Debian/Ubuntu packages from the repository.
#
#   packaging/debian/build-deb.sh binary [output]             → .deb (CI, nightly, release)
#   packaging/debian/build-deb.sh source <series> [output]    → source package for the Launchpad PPA
#
# Environment:
#   ZEN_VERSION_SUFFIX  version suffix (empty = release, "-nightly" = nightly)
#   ZEN_PPA_REVISION    counter for re-uploads of the same version to the PPA (default 1)
#   DEBSIGN_KEYID      key for signing the source package (unsigned otherwise)
#
# The package version follows the program version (tools/scripts/version.py): 2026.12.137 →
# 2026.12.137-1. Nightly builds have no version number (nightly-<commit>); their package version
# 0~nightly<commit time>+<commit>-1 sorts them by time and below every release.
# Source packages get the series name appended (2026.12.137-1~ppa1~noble1) so that every Ubuntu
# version has its own package.
set -euo pipefail

mode=${1:?binary or source}
root=$(cd "$(dirname "$0")/../.." && pwd)
project_version=$(python3 "$root/tools/scripts/version.py")
suffix=${ZEN_VERSION_SUFFIX-}
if [[ $suffix == -nightly ]]; then
    # Nightly builds have no version number (they are named nightly-<commit>). The package version
    # only has to sort them by time and below every release: 0~nightly<commit time>+<commit>.
    commit=$(git -C "$root" rev-parse HEAD)
    stamp=$(TZ=UTC git -C "$root" log -1 --format=%cd --date=format-local:%Y%m%d%H%M%S HEAD)
    upstream="0~nightly${stamp}+${commit::7}"
else
    upstream="${project_version}${suffix//-/\~}"
fi
maintainer=$(sed -n 's/^Maintainer: //p' "$root/debian/control")

case "$mode" in
    binary) series=unstable; debversion="$upstream-1"; out=${2:-"$root/build/deb"} ;;
    source) series=${2:?Ubuntu series, e.g. noble}; out=${3:-"$root/build/ppa"}
            debversion="$upstream-1~ppa${ZEN_PPA_REVISION:-1}~${series}1" ;;
    *) echo "Unknown mode: $mode" >&2; exit 2 ;;
esac

work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
src="$work/zenolith-$upstream"
mkdir -p "$src" "$out"
# Only versioned files (as in the release tarball); uncommitted changes are included.
git -C "$root" ls-files -z --cached --others --exclude-standard | (cd "$root" && xargs -0 cp --parents -t "$src")
# The copy has no Git history: it carries the version as a file.
printf '%s\n' "$project_version" > "$src/VERSION"
[[ $suffix == -nightly ]] && printf '%s\n' "$commit" > "$src/COMMIT"
tar -C "$work" --exclude="zenolith-$upstream/debian" -cJf "$work/zenolith_$upstream.orig.tar.xz" "zenolith-$upstream"

{
    printf 'zenolith (%s) %s; urgency=medium\n\n' "$debversion" "$series"
    printf '  * %s %s.\n\n' "Build from" "$(git -C "$root" rev-parse --short HEAD 2>/dev/null || echo "working copy")"
    printf ' -- %s  %s\n\n' "$maintainer" "$(date -R -u ${SOURCE_DATE_EPOCH:+-d @$SOURCE_DATE_EPOCH})"
    cat "$root/debian/changelog"
} > "$src/debian/changelog"

# Write the version suffix into the package (Launchpad builds without our environment).
sed -i "s|^ZEN_VERSION_SUFFIX ?=.*|ZEN_VERSION_SUFFIX ?= $suffix|" "$src/debian/rules"

cd "$src"
if [[ $mode == binary ]]; then
    dpkg-buildpackage -b -us -uc
    mv "$work"/*.deb "$out"/
else
    sign=(-us -uc)
    [[ -n "${DEBSIGN_KEYID:-}" ]] && sign=("-k$DEBSIGN_KEYID")
    dpkg-buildpackage -S -sa -d "${sign[@]}"
    mv "$work"/zenolith_"$upstream"* "$out"/
fi
ls -1 "$out"
