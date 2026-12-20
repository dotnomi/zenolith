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
#   DEBFULLNAME, DEBEMAIL  who built the package (changelog entry; for the PPA the owner of the
#                      signing key), otherwise the maintainer from debian/control
#
# The package version follows the program version (tools/scripts/version.py): 2026.12.137 →
# 2026.12.137-1. Nightly builds carry <last release>+nightly.<commits since it>.<commit>, e.g.
# 2026.12.137+nightly.7.7054c3d-1: after that release, before the next one.
# Source packages get the series name appended (2026.12.137-1~ppa1~noble1) so that every Ubuntu
# version has its own package.
set -euo pipefail

mode=${1:?binary or source}
root=$(cd "$(dirname "$0")/../.." && pwd)
suffix=${ZEN_VERSION_SUFFIX-}
if [[ $suffix == -nightly ]]; then
    # Nightly: <last release>+nightly.<commits since it>.<commit> (version.py nightly)
    project_version=$(python3 "$root/tools/scripts/version.py" nightly)
    upstream=$project_version
else
    project_version=$(python3 "$root/tools/scripts/version.py")
    upstream="${project_version}${suffix//-/\~}"
fi
maintainer=$(sed -n 's/^Maintainer: //p' "$root/debian/control")
if [[ -n "${DEBFULLNAME:-}" && -n "${DEBEMAIL:-}" ]]; then
    maintainer="$DEBFULLNAME <$DEBEMAIL>"
fi

case "$mode" in
    binary) series=unstable; debversion="$upstream-1"; out=${2:-"$root/build/deb"} ;;
    source) series=${2:?Ubuntu series, e.g. noble}; out=${3:-"$root/build/ppa"}
            debversion="$upstream-1~ppa${ZEN_PPA_REVISION:-1}~${series}1" ;;
    *) echo "Unknown mode: $mode" >&2; exit 2 ;;
esac

mkdir -p "$out"
out=$(cd "$out" && pwd) # the build changes directories: keep the output path absolute

work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
src="$work/zenolith-$upstream"
mkdir -p "$src" "$out"
# Only versioned files (as in the release tarball); uncommitted changes are included.
# Never the output folder itself, should it lie inside the checkout.
skip=${out#"$root"/}
git -C "$root" ls-files -z --cached --others --exclude-standard |
    { if [[ $skip != "$out" ]]; then grep -zv "^$skip/" || true; else cat; fi; } |
    (cd "$root" && xargs -0 cp --parents -t "$src")
# The copy has no Git history: it carries the version as a file.
printf '%s\n' "$project_version" > "$src/VERSION"
# The same for the commits of the unreleased changelog entries (nightly labels in What's New).
python3 "$root/tools/scripts/changelog.py" commits "$src/COMMITS"
# The PPA takes one upstream tarball per version for all Ubuntu series: build it reproducibly and
# reuse it if the output folder already has it, so every series uploads the same bytes.
orig="zenolith_$upstream.orig.tar.xz"
if [[ $mode == source && -f "$out/$orig" ]]; then
    cp "$out/$orig" "$work/$orig"
else
    epoch=$(git -C "$root" log -1 --format=%ct 2>/dev/null || date +%s)
    tar -C "$work" --exclude="zenolith-$upstream/debian" --sort=name --mtime="@$epoch" \
        --owner=0 --group=0 --numeric-owner --pax-option=exthdr.name=%d/PaxHeaders/%f,delete=atime,delete=ctime \
        -cf - "zenolith-$upstream" | xz -6 -T1 > "$work/$orig"
fi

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
    # Debug symbols (zenolith-dbgsym_….ddeb, made by dh_strip on Ubuntu) into a folder of their own
    if compgen -G "$work/*.ddeb" >/dev/null; then mkdir -p "$out/debug" && mv "$work"/*.ddeb "$out/debug/"; fi
else
    sign=(-us -uc)
    [[ -n "${DEBSIGN_KEYID:-}" ]] && sign=("-k$DEBSIGN_KEYID")
    dpkg-buildpackage -S -sa -d "${sign[@]}"
    mv -f "$work"/zenolith_"$upstream"* "$out"/
fi
ls -1 "$out"
