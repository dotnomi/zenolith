#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Builds the RPM source package (.src.rpm) of the committed state (HEAD) for Fedora COPR.
# COPR builds the binary packages from it for every Fedora version enabled in the project.
#
#   packaging/rpm/build-srpm.sh [output]          default: build/rpm
#
# Needs rpmbuild (Fedora: rpm-build). Environment:
#   ZEN_VERSION_SUFFIX           empty = release, "-nightly" = nightly build
#   PACKAGER_NAME, PACKAGER_EMAIL  author of the changelog entry
#
# Package version: the release version (2026.12.137), or for nightly builds the nightly version
# with "^" instead of "+" (0^nightly.45.15ceb71): RPM sorts "^" after the release it follows and
# before the next one.
set -euo pipefail

root=$(cd "$(dirname "$0")/../.." && pwd)
out=$(mkdir -p "${1:-$root/build/rpm}" && cd "${1:-$root/build/rpm}" && pwd)
suffix=${ZEN_VERSION_SUFFIX-}
homepage=$(sed -n 's/^set(ZEN_HOMEPAGE "\(.*\)")$/\1/p' "$root/CMakeLists.txt")
commit=$(git -C "$root" rev-parse HEAD)

if [[ $suffix == -nightly ]]; then
    version=$(python3 "$root/tools/scripts/version.py" nightly)
    rpm_version=${version/+/^}
    change="Nightly build of $homepage/commit/$commit"
else
    version=$(python3 "$root/tools/scripts/version.py")
    rpm_version=$version
    change="Release $version: $homepage/releases/tag/v$version"
fi
packager="Zenolith Maintainers <maintainers@zenolith.invalid>"
[[ -n ${PACKAGER_NAME:-} && -n ${PACKAGER_EMAIL:-} ]] && packager="$PACKAGER_NAME <$PACKAGER_EMAIL>"
date=$(LC_ALL=C date -u -d "@$(git -C "$root" log -1 --format=%ct)" '+%a %b %d %Y')

work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
mkdir -p "$work"/{SOURCES,SPECS,SRPMS}

# Without Git history the build takes the version from the VERSION file.
printf '%s\n' "$version" > "$work/VERSION"
python3 "$root/tools/scripts/changelog.py" commits "$work/COMMITS" # commits of the changelog entries
git -C "$root" archive --format=tar.gz --prefix="zenolith-$version/" \
    --add-file="$work/VERSION" --add-file="$work/COMMITS" -o "$work/SOURCES/zenolith-$version.tar.gz" HEAD

sed -e "s|@RPM_VERSION@|$rpm_version|g" -e "s|@VERSION@|$version|g" \
    -e "s|@SUFFIX@|$suffix|g" -e "s|@HOMEPAGE@|$homepage|g" \
    -e "s|@DATE@|$date|g" -e "s|@PACKAGER@|$packager|g" -e "s|@CHANGE@|$change|g" \
    "$root/packaging/rpm/zenolith.spec.in" > "$work/SPECS/zenolith.spec"

rpmbuild --define "_topdir $work" -bs "$work/SPECS/zenolith.spec"
mv -f "$work"/SRPMS/*.src.rpm "$out"/
ls "$out"/*.src.rpm
