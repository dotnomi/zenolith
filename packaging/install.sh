#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# Installs, updates or removes Zenolith, the way that suits this Linux distribution:
#   Ubuntu and derivatives  PPA (updates with the system)
#   Fedora                  COPR (updates with the system)
#   Arch Linux              builds the package zenolith-git with makepkg
#   anything else           AppImage in ~/.local/bin, after its checksum is checked
# Older versions come as AppImage everywhere: package repositories only hold the newest one.
#
#   curl -fsSL https://raw.githubusercontent.com/dotnomi/zenolith/main/packaging/install.sh | sh
#
# Without options it asks (what to do, which channel, which version). Options for scripts: see
# --help. POSIX sh, so that `curl … | sh` works everywhere; questions are read from the terminal.
set -eu

OWNER=dotnomi
REPO=$OWNER/zenolith
NIGHTLY_REPO=$OWNER/zenolith-nightly
APP_ID=io.github.$OWNER.zenolith
UBUNTU_SERIES="noble resolute stonking" # series the PPA builds for (packaging/debian/build-ppa-sources.sh)
FEDORA_RELEASES="43 44 45"              # chroots of the COPR projects
OS_RELEASE=${ZEN_OS_RELEASE:-/etc/os-release}
API=https://api.github.com/repos
BIN_DIR=${XDG_BIN_HOME:-$HOME/.local/bin}
DATA_DIR=${XDG_DATA_HOME:-$HOME/.local/share}
STATE=$DATA_DIR/zenolith/install.conf # AppImage installs: channel and build

usage() {
    cat <<'EOF'
Zenolith installer: install, update or remove Zenolith.

Without options it asks what to do. For scripts:
  --install | --update | --uninstall   what to do
  --channel release|nightly            stable releases or builds of every change (default: release,
                                       nightly until the first release)
  --version <tag>                      an older build as AppImage, e.g. nightly-20261220-0228-783ba26
                                       (default: latest)
  --appimage                           the AppImage even where a package repository exists
  --yes                                ask nothing, take the defaults
  --dry-run                            only show what would be done
EOF
}

# --- Options ------------------------------------------------------------------------------------

action="" channel="" version=latest force_appimage=false assume_yes=false dry_run=false
while [ $# -gt 0 ]; do
    case $1 in
        --install) action=install ;;
        --update) action=update ;;
        --uninstall | --remove) action=uninstall ;;
        --channel) channel=${2:-}; shift ;;
        --nightly) channel=nightly ;;
        --version) version=${2:-}; shift ;;
        --appimage) force_appimage=true ;;
        -y | --yes) assume_yes=true ;;
        --dry-run) dry_run=true ;;
        -h | --help) usage; exit 0 ;;
        *) echo "Unknown option: $1 (see --help)" >&2; exit 2 ;;
    esac
    shift
done
case $channel in "" | release | nightly) ;; *) echo "Channel is release or nightly." >&2; exit 2 ;; esac
[ -n "$version" ] || version=latest

# --- Output and questions -----------------------------------------------------------------------

if [ -t 1 ]; then
    BOLD=$(printf '\033[1m') DIM=$(printf '\033[2m') ACCENT=$(printf '\033[35m') RED=$(printf '\033[31m') RESET=$(printf '\033[0m')
else
    BOLD="" DIM="" ACCENT="" RED="" RESET=""
fi
say() { printf '%s\n' "$*"; }
step() { printf '\n%s%s%s\n' "$BOLD" "$*" "$RESET"; }
fail() { printf '%sError:%s %s\n' "$RED" "$RESET" "$*" >&2; exit 1; }
has() { command -v "$1" >/dev/null 2>&1; }
contains() { case " $2 " in *" $1 "*) return 0 ;; *) return 1 ;; esac; }

# Questions come from the terminal, also when the script itself arrives through a pipe.
interactive=false
if ! "$assume_yes" && (: </dev/tty) 2>/dev/null; then
    interactive=true
fi

# choose <question> <default number> <option>…: prints the number of the chosen option.
choose() {
    question=$1 default=$2
    shift 2
    if ! "$interactive"; then
        echo "$default"
        return
    fi
    {
        printf '\n%s%s%s\n' "$BOLD" "$question" "$RESET"
        n=1
        for option in "$@"; do
            if [ "$n" -eq "$default" ]; then
                printf '  %s%d)%s %s %s(default)%s\n' "$ACCENT" "$n" "$RESET" "$option" "$DIM" "$RESET"
            else
                printf '  %s%d)%s %s\n' "$ACCENT" "$n" "$RESET" "$option"
            fi
            n=$((n + 1))
        done
    } >/dev/tty
    while :; do
        printf 'Choice [%d]: ' "$default" >/dev/tty
        read -r answer </dev/tty || answer=""
        answer=${answer:-$default}
        case $answer in
            *[!0-9]*) ;;
            *) if [ "$answer" -ge 1 ] && [ "$answer" -le $# ]; then echo "$answer"; return; fi ;;
        esac
        printf 'Please enter a number from 1 to %d.\n' $# >/dev/tty
    done
}

confirm() { # <question>: yes is the default
    "$interactive" || return 0
    printf '\n%s%s%s [Y/n] ' "$BOLD" "$1" "$RESET" >/dev/tty
    read -r answer </dev/tty || answer=""
    case $answer in [nN]*) return 1 ;; *) return 0 ;; esac
}

# --- Running commands ---------------------------------------------------------------------------

run() { # shows the command, runs it unless --dry-run
    printf '  %s$ %s%s\n' "$DIM" "$*" "$RESET"
    "$dry_run" || "$@"
}

as_root() {
    if [ "$(id -u)" -eq 0 ]; then
        run "$@"
    elif has sudo; then
        run sudo "$@"
    else
        fail "this needs root rights, but sudo is missing. Run the script as root."
    fi
}

fetch() { # <url> [<file>]: to the file or to stdout
    if has curl; then
        if [ $# -eq 2 ]; then curl -fsSL -o "$2" "$1"; else curl -fsSL "$1"; fi
    elif has wget; then
        if [ $# -eq 2 ]; then wget -qO "$2" "$1"; else wget -qO- "$1"; fi
    else
        fail "neither curl nor wget is installed."
    fi
}

# Tags of the newest builds of a channel, newest first (GitHub API, no token needed).
tags_of() { # <channel> <count>
    if [ "$1" = nightly ]; then repo=$NIGHTLY_REPO; else repo=$REPO; fi
    fetch "$API/$repo/releases?per_page=$2" 2>/dev/null |
        sed -n 's/^ *"tag_name": *"\([^"]*\)".*/\1/p' || true
}

# --- This system --------------------------------------------------------------------------------

ID="" ID_LIKE="" VERSION_ID="" UBUNTU_CODENAME="" VERSION_CODENAME="" PRETTY_NAME=""
# shellcheck disable=SC1090
[ -r "$OS_RELEASE" ] && . "$OS_RELEASE"
series=${UBUNTU_CODENAME:-$VERSION_CODENAME}

# How this system gets Zenolith from a package repository: ppa, copr, arch or appimage.
native_method() {
    if contains ubuntu "$ID $ID_LIKE" && contains "$series" "$UBUNTU_SERIES"; then
        echo ppa
    elif [ "$ID" = fedora ] && contains "$VERSION_ID" "$FEDORA_RELEASES"; then
        echo copr
    elif contains arch "$ID $ID_LIKE"; then
        echo arch
    else
        echo appimage
    fi
}

# What is installed now: sets installed_method, installed_channel, installed_version.
installed_method="" installed_channel="" installed_version=""
detect_installed() {
    if has dpkg-query && dpkg-query -W -f '${Status}' zenolith 2>/dev/null | grep -q 'ok installed'; then
        installed_method=ppa
        installed_version=$(dpkg-query -W -f '${Version}' zenolith)
        installed_channel=release
        if grep -qs "zenolith-nightly" /etc/apt/sources.list.d/*; then installed_channel=nightly; fi
    elif has rpm && rpm -q zenolith >/dev/null 2>&1; then
        installed_method=copr
        installed_version=$(rpm -q --qf '%{VERSION}' zenolith)
        installed_channel=release
        if grep -qs "zenolith-nightly" /etc/yum.repos.d/*; then installed_channel=nightly; fi
    elif has pacman && pacman -Q zenolith-git >/dev/null 2>&1; then
        installed_method=arch
        installed_version=$(pacman -Q zenolith-git | awk '{ print $2 }')
        installed_channel=nightly
    elif [ -f "$BIN_DIR/zenolith" ] && [ -f "$STATE" ]; then
        installed_method=appimage
        installed_channel=$(sed -n 's/^channel=//p' "$STATE")
        installed_version=$(sed -n 's/^build=//p' "$STATE")
    fi
}

method_name() {
    case $1 in
        ppa) echo "Ubuntu PPA" ;;
        copr) echo "Fedora COPR" ;;
        arch) echo "Arch Linux package" ;;
        appimage) echo "AppImage in $BIN_DIR" ;;
    esac
}

# --- Ways to install ----------------------------------------------------------------------------

repo_suffix() { if [ "$1" = nightly ]; then echo -nightly; fi; }

install_ppa() { # <channel>
    ppa=ppa:$OWNER/zenolith$(repo_suffix "$1")
    step "Adding $ppa and installing Zenolith"
    has add-apt-repository || as_root apt-get install -y software-properties-common
    as_root add-apt-repository -y "$ppa"
    as_root apt-get install -y zenolith
}

install_copr() { # <channel>
    copr=$OWNER/zenolith$(repo_suffix "$1")
    step "Enabling the COPR $copr and installing Zenolith"
    dnf copr --help >/dev/null 2>&1 || as_root dnf install -y 'dnf-command(copr)'
    as_root dnf copr enable -y "$copr"
    as_root dnf install -y zenolith
}

install_arch() {
    step "Building the package zenolith-git (current state of main)"
    [ "$(id -u)" -ne 0 ] || fail "makepkg does not run as root. Start the script as a normal user."
    if ! has makepkg || ! has git; then as_root pacman -S --needed --noconfirm base-devel git; fi
    work=$(mktemp -d)
    trap 'rm -rf "$work"' EXIT
    printf '  %s$ fetch PKGBUILD into %s%s\n' "$DIM" "$work" "$RESET"
    fetch "https://raw.githubusercontent.com/$REPO/main/packaging/aur/PKGBUILD-git.in" |
        sed -e 's|@VERSION@|0|' -e "s|@HOMEPAGE@|https://github.com/$REPO|" >"$work/PKGBUILD"
    if "$dry_run"; then
        printf '  %s$ (cd %s && makepkg -si)%s\n' "$DIM" "$work" "$RESET"
    else
        (cd "$work" && makepkg -si --noconfirm)
    fi
}

install_appimage() { # <channel> <tag or latest>
    case $(uname -m) in
        x86_64 | amd64) arch=x86_64 ;;
        aarch64 | arm64) arch=aarch64 ;;
        *) fail "there is no AppImage for $(uname -m)." ;;
    esac
    # Built on Ubuntu 24.04: needs its glibc (2.39) or newer.
    glibc=$(getconf GNU_LIBC_VERSION 2>/dev/null | awk '{ print $2 }')
    if [ -n "$glibc" ] && [ "$(printf '%s\n2.39\n' "$glibc" | sort -V | head -n1)" != 2.39 ]; then
        fail "the AppImage needs glibc 2.39 or newer (Ubuntu 24.04, Fedora 40 or later); this system has $glibc."
    fi
    if [ "$1" = nightly ]; then repo=$NIGHTLY_REPO; else repo=$REPO; fi
    if [ "$2" = latest ]; then
        base=https://github.com/$repo/releases/latest/download
        build=$(tags_of "$1" 1)
    else
        base=https://github.com/$repo/releases/download/$2
        build=$2
    fi
    step "Installing the AppImage ($arch, ${build:-latest $1 build})"
    sums=$(fetch "$base/SHA256SUMS") || fail "could not load the file list of ${build:-the latest build}."
    file=$(printf '%s\n' "$sums" | awk -v a="-$arch.AppImage" 'substr($2, length($2) - length(a) + 1) == a { print $2; exit }')
    [ -n "$file" ] || fail "${build:-the latest build} has no AppImage for $arch."
    sum=$(printf '%s\n' "$sums" | awk -v f="$file" '$2 == f { print $1 }')
    target=$BIN_DIR/zenolith
    run mkdir -p "$BIN_DIR" "$(dirname "$STATE")"
    printf '  %s$ fetch %s → %s (checksum checked)%s\n' "$DIM" "$file" "$target" "$RESET"
    if ! "$dry_run"; then
        tmp=$target.download
        fetch "$base/$file" "$tmp"
        actual=$( (sha256sum "$tmp" 2>/dev/null || shasum -a 256 "$tmp") | awk '{ print $1 }')
        if [ "$actual" != "$sum" ]; then
            rm -f "$tmp"
            fail "the checksum of $file does not match. Nothing was changed."
        fi
        chmod 755 "$tmp"
        mv -f "$tmp" "$target"
        pinned=yes
        [ "$2" = latest ] && pinned=no
        printf 'channel=%s\nbuild=%s\npinned=%s\n' "$1" "$build" "$pinned" >"$STATE"
    fi
    case ":$PATH:" in
        *":$BIN_DIR:"*) ;;
        *) say "Note: $BIN_DIR is not in PATH; start Zenolith with $target." ;;
    esac
    say "App menu entry, file types and thumbnails: in Zenolith's settings, \"Register with System\"."
}

# --- Removing -----------------------------------------------------------------------------------

uninstall() { # <method> <channel>
    step "Removing Zenolith ($(method_name "$1"))"
    case $1 in
        ppa)
            as_root apt-get remove -y zenolith
            as_root add-apt-repository -y --remove "ppa:$OWNER/zenolith$(repo_suffix "$2")"
            ;;
        copr)
            as_root dnf remove -y zenolith
            as_root dnf copr remove -y "$OWNER/zenolith$(repo_suffix "$2")"
            ;;
        arch) as_root pacman -R --noconfirm zenolith-git ;;
        appimage)
            run rm -f "$BIN_DIR/zenolith" "$STATE"
            # What "Register with System" set up in the user profile (DesktopIntegration.cpp)
            for path in "applications/$APP_ID.desktop" "mime/packages/$APP_ID.xml" "thumbnailers/$APP_ID.thumbnailer" \
                "icons/hicolor/scalable/apps/$APP_ID.svg" "icons/hicolor/48x48/apps/$APP_ID.svg" \
                "icons/hicolor/32x32/apps/$APP_ID.svg" "icons/hicolor/24x24/apps/$APP_ID.svg" \
                "icons/hicolor/16x16/apps/$APP_ID.svg"; do
                if [ -e "$DATA_DIR/$path" ]; then run rm -f "$DATA_DIR/$path"; fi
            done
            if has update-mime-database; then run update-mime-database "$DATA_DIR/mime" || true; fi
            if has update-desktop-database; then run update-desktop-database "$DATA_DIR/applications" || true; fi
            ;;
    esac
    say "Your settings in ~/.config/zenolith stay; delete the folder to remove them too."
}

# --- A running Zenolith -------------------------------------------------------------------------

# Replacing or removing the program while it runs can break it: ask to close it first.
# Zombies (state Z) don't count: they stay in containers without an init process.
running() {
    has ps || return 1
    ps -eo stat=,comm= 2>/dev/null | awk '$2 == "zenolith" && $1 !~ /^Z/ { found = 1 } END { exit !found }'
}
ensure_closed() {
    while running; do
        if ! "$interactive"; then
            fail "Zenolith is running. Close it and start the script again."
        fi
        case $(choose "Zenolith is running. Close it first, after saving your images." 1 \
            "I closed it – continue" "Close it now (unsaved changes are lost)" "Cancel") in
            1) ;;
            2)
                run pkill -x zenolith || true
                for _ in 1 2 3 4 5 6 7 8 9 10; do running || break; sleep 0.5; done
                if running; then run pkill -KILL -x zenolith || true; sleep 1; fi
                ;;
            3) exit 0 ;;
        esac
        if "$dry_run"; then break; fi
    done
}

# --- Main ---------------------------------------------------------------------------------------

printf '%sZenolith installer%s %s· %s%s\n' "$BOLD" "$RESET" "$DIM" "${PRETTY_NAME:-$(uname -s)}" "$RESET"
detect_installed
native=$(native_method)
if [ -n "$installed_method" ]; then
    say "Installed: ${installed_version:-unknown version} ($(method_name "$installed_method"), $installed_channel)"
else
    say "Not installed yet. Way for this system: $(method_name "$native")"
fi

ensure_closed

release_exists=false
if [ -n "$(tags_of release 1)" ]; then release_exists=true; fi

# What to do (an older version or the AppImage only make sense as a new installation)
if [ -z "$action" ] && { [ "$version" != latest ] || "$force_appimage"; }; then action=install; fi
if [ -z "$action" ]; then
    if [ -n "$installed_method" ]; then
        case $(choose "What do you want to do?" 1 "Update" "Install again (other channel or version)" "Uninstall") in
            1) action=update ;;
            2) action=install ;;
            3) action=uninstall ;;
        esac
    else
        action=install
    fi
fi

if [ "$action" = uninstall ]; then
    [ -n "$installed_method" ] || fail "Zenolith is not installed (or not in a way this script knows)."
    confirm "Remove Zenolith?" || exit 0
    uninstall "$installed_method" "$installed_channel"
    step "Zenolith was removed."
    exit 0
fi

# Channel
if [ -z "$channel" ]; then
    release_option="Release – stable versions"
    n=1
    if ! "$release_exists"; then
        release_option="Release – stable versions (none yet)"
        n=2
    elif [ "${installed_channel:-release}" = nightly ]; then
        n=2
    fi
    while [ -z "$channel" ]; do
        case $(choose "Which channel?" "$n" "$release_option" "Nightly – every change, may be unstable") in
            1)
                if "$release_exists"; then
                    channel=release
                else
                    say "There is no stable release yet. Until then, Zenolith comes as nightly builds."
                    "$interactive" || channel=nightly
                fi
                ;;
            2) channel=nightly ;;
        esac
    done
fi
if [ "$channel" = release ] && ! "$release_exists"; then
    fail "there is no stable release yet. Use --channel nightly."
fi

# Version (only when installing; an update always takes the newest)
if [ "$action" = install ] && [ "$version" = latest ] && "$interactive"; then
    if [ "$(choose "Which version?" 1 "Latest" "An older build (as AppImage, no automatic updates)")" = 2 ]; then
        tags=$(tags_of "$channel" 10)
        [ -n "$tags" ] || fail "could not load the list of builds."
        # shellcheck disable=SC2086
        set -- $tags
        pick=$(choose "Which build?" 1 "$@")
        version=$(printf '%s\n' "$tags" | sed -n "${pick}p")
    fi
fi

# Way: older builds only as AppImage
way=$native
if "$force_appimage" || [ "$version" != latest ]; then way=appimage; fi
if [ "$way" = arch ] && [ "$channel" = release ]; then
    say "Arch Linux: stable releases will come from the AUR; until then the development package."
fi

if [ "$action" = update ]; then
    [ -n "$installed_method" ] || fail "Zenolith is not installed yet. Use --install."
    if [ "$channel" = "$installed_channel" ]; then
        case $installed_method in
            ppa) step "Updating"; as_root apt-get update; as_root apt-get install -y --only-upgrade zenolith ;;
            copr) step "Updating"; as_root dnf upgrade -y zenolith ;;
            arch) install_arch ;;
            appimage) install_appimage "$channel" latest ;;
        esac
        if "$dry_run"; then step "Dry run: nothing was changed."; else step "Zenolith is up to date."; fi
        exit 0
    fi
    way=$installed_method # another channel: remove, then install the same way from the other one
fi

shown_version=$version
[ "$version" = latest ] && shown_version="latest version"
summary="Install Zenolith ($channel, $shown_version) as $(method_name "$way")"
if [ -n "$installed_method" ]; then summary="$summary, replacing the current installation"; fi
confirm "$summary?" || exit 0
if [ -n "$installed_method" ]; then uninstall "$installed_method" "$installed_channel"; fi
case $way in
    ppa) install_ppa "$channel" ;;
    copr) install_copr "$channel" ;;
    arch) install_arch ;;
    appimage) install_appimage "$channel" "$version" ;;
esac
if "$dry_run"; then step "Dry run: nothing was changed."; else step "Done. Start Zenolith from the app menu or with: zenolith"; fi
