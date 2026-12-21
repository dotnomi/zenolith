<div align="center">

<img src="packaging/linux/icons/app.svg" width="112" alt="Zenolith logo: an ensō with a stone">

# Zenolith

A fast, native image editor for Linux with the familiar Paint.NET workflow:
layers, selections, adjustments, effects and `.pdn` files.

[![CI](https://github.com/dotnomi/zenolith/actions/workflows/ci.yml/badge.svg)](https://github.com/dotnomi/zenolith/actions/workflows/ci.yml)
[![Latest nightly](https://img.shields.io/github/v/release/dotnomi/zenolith-nightly?label=latest%20nightly&color=7c3aed)](https://github.com/dotnomi/zenolith-nightly/releases/latest)
[![Ubuntu PPA](https://img.shields.io/badge/dynamic/json?url=https%3A%2F%2Fapi.launchpad.net%2Fdevel%2F~dotnomi%2F%2Barchive%2Fubuntu%2Fzenolith-nightly%3Fws.op%3DgetBuildRecords%26ws.size%3D1&query=%24.entries%5B0%5D.buildstate&label=Ubuntu%20PPA&color=e95420&logo=ubuntu)](https://launchpad.net/~dotnomi/+archive/ubuntu/zenolith-nightly)
[![Fedora COPR](https://img.shields.io/badge/dynamic/json?url=https%3A%2F%2Fcopr.fedorainfracloud.org%2Fapi_3%2Fpackage%3Fownername%3Ddotnomi%26projectname%3Dzenolith-nightly%26packagename%3Dzenolith%26with_latest_build%3Dtrue&query=%24.builds.latest.state&label=Fedora%20COPR&color=51a2da&logo=fedora)](https://copr.fedorainfracloud.org/coprs/dotnomi/zenolith-nightly/)
[![Platform](https://img.shields.io/badge/platform-Linux-555555)](#install)
[![Built with generative AI](https://img.shields.io/badge/built%20with-generative%20AI-c28a00)](#disclaimer)
[![License](https://img.shields.io/github/license/dotnomi/zenolith)](LICENSE)

**[Download nightly](https://github.com/dotnomi/zenolith-nightly/releases/latest)** · [User guide](https://github.com/dotnomi/zenolith/wiki) · [Screenshots](https://github.com/dotnomi/zenolith/wiki/Screenshots) · [Roadmap](https://github.com/dotnomi/zenolith/wiki/Roadmap) · [Report a bug](https://github.com/dotnomi/zenolith/issues)

</div>

<picture>
  <source media="(prefers-color-scheme: dark)" srcset=".github/images/main-window-dark.png">
  <img src=".github/images/main-window-light.png" alt="Zenolith main window with an image open">
</picture>

<p align="center"><a href="https://github.com/dotnomi/zenolith/wiki/Screenshots">More screenshots</a></p>

## Disclaimer

> [!IMPORTANT]
> **Zenolith is built with generative AI.** Its code is written with Claude by Anthropic. Every
> change is tested and reviewed by a human before it lands, backed by unit, UI, image comparison
> and sanitizer tests. Direction, design and decisions are made by people.

> [!NOTE]
> Zenolith is an independent project and is not affiliated with dotPDN LLC. Paint.NET is a
> trademark of dotPDN LLC. Zenolith is written from scratch; all code, icons and graphics are
> original work.

## Contents

- [Disclaimer](#disclaimer)
- [Features](#features)
- [Install](#install)
- [Build from source](#build-from-source)
- [Report a bug](#report-a-bug)
- [Contributing](#contributing)
- [License](#license)

## Features

Zenolith is in early development and has no stable release yet. This is what you can already do
with the current nightly build:

- **Open and save your images** as PNG, JPEG, WebP, AVIF, HEIC, JPEG XL, JPEG XR, GIF, TIFF,
  BMP, TGA, DDS or Paint.NET `.pdn` with all layers. Color profiles and photo metadata stay intact.
- **Work in layers** with blend modes, opacity and several images open side by side in tabs.
- **Paint and draw** with brush, pencil, eraser, fill, gradients, lines, curves, shapes and text,
  with pen pressure on drawing tablets.
- **Select and transform** with rectangle, ellipse, lasso and magic wand, then move, rotate or scale
  the selection or its pixels.
- **Retouch and adjust** with clone stamp, recolor, curves, levels, hue and saturation and many more
  adjustments.
- **Apply effects** like blurs, distortions, noise and artistic filters, previewed live on the
  canvas while you move the sliders.
- **Undo anything** in the history panel, and get your unsaved images back after a crash. If
  Zenolith crashes, it offers a prefilled bug report.
- **Add plugins** with new effects, file formats, tools, commands, windows and settings, installed
  from the reviewed [plugin catalog](https://github.com/dotnomi/zenolith-plugin-catalog), from a
  file or from a plugin's GitHub repository, with updates. Writing your own starts in the
  [plugin SDK](sdk/).
- **Feel at home on Linux:** light and dark theme, accent colors, thumbnails for `.pdn` files in the
  file manager, drag and drop, printing, scanning, HiDPI screens, English and German.

How everything works is explained in the [user guide](https://github.com/dotnomi/zenolith/wiki), and
what comes next in the [roadmap](https://github.com/dotnomi/zenolith/wiki/Roadmap).

## Install

Until the first stable release, Zenolith comes as **nightly builds**, built once a day from
the newest state of `main`. All packages are available for PCs (x86_64) and ARM 64-bit.

**Quickest way:** one command installs Zenolith the way that suits your distribution, and later
updates or removes it. It asks which channel and version you want:

```bash
curl -fsSL https://raw.githubusercontent.com/dotnomi/zenolith/main/packaging/install.sh | sh
```

Or set it up yourself:

**Ubuntu 24.04 and newer, Zorin OS 18, Linux Mint 22** (updates with the system):

```bash
sudo add-apt-repository ppa:dotnomi/zenolith-nightly
```

```bash
sudo apt install zenolith
```

**Fedora** (updates with the system):

```bash
sudo dnf copr enable dotnomi/zenolith-nightly
```

```bash
sudo dnf install zenolith
```

**Arch Linux:** build the `zenolith-git` package from this repository (it will be on the AUR once
new AUR accounts can be registered again, see [#7](https://github.com/dotnomi/zenolith/issues/7)):

```bash
git clone https://github.com/dotnomi/zenolith.git && cd zenolith
```

```bash
python3 packaging/aur/update-aur.py git build/aur && cd build/aur/zenolith-git && makepkg -si
```

**Any other Linux:** download the AppImage from the [latest nightly build](https://github.com/dotnomi/zenolith-nightly/releases/latest).
It needs no installation:

```bash
chmod +x Zenolith-nightly-*-$(uname -m).AppImage && ./Zenolith-nightly-*-$(uname -m).AppImage
```

HEIC photos use the patented HEVC codec, which the AppImage does not include. To open them, install
the HEVC plugin of libheif with your package manager (`libheif-plugin-libde265` on Ubuntu,
`libheif-freeworld` from RPM Fusion on Fedora); the AppImage finds it on its own.

The same page also has single `.deb` and `.rpm` files, and the [wiki](https://github.com/dotnomi/zenolith/wiki/Installation)
explains every way in detail.

## Build from source

On Ubuntu 24.04 and derivatives, the system packages are enough:

```bash
sudo apt install cmake ninja-build g++ pkgconf qt6-base-dev libpng-dev libjpeg-turbo8-dev zlib1g-dev libtiff-dev libwebp-dev libheif-dev libjxl-dev libjxr-dev libssl-dev
```

Build, test and run:

```bash
cmake --preset dev && cmake --build --preset dev
```

```bash
ctest --preset dev
```

```bash
./build/dev/src/app/zenolith
```

<details><summary>Options and presets</summary>

- `--theme light|dark|system`: color scheme
- `--system-titlebar`: use the system title bar
- `--new-instance`: always open a new window

Presets: `dev`, `release`, `asan` (AddressSanitizer and UBSan), `ci-gcc`, `ci-clang`.

To try Zenolith on another machine without installing it, `packaging/linux/portable/make-portable.sh`
creates `build/portable/Zenolith-<version>-x86_64`, a single file that starts with a double click.

</details>

## Report a bug

Open an [issue](https://github.com/dotnomi/zenolith/issues) with your Zenolith version
(*Help → What's New*, or `zenolith --version`), your distribution and the steps that lead to the
problem. A small image that shows it helps a lot.

After a crash, Zenolith shows a dialog: **Report on GitHub** opens a filled-in issue and the report
zip to attach. Reports stay on your computer (`~/.local/state/zenolith/crashes`) until you share
them.

## Contributing

Bug reports, ideas and translations are very welcome. For code changes, please open an issue first.
See [CONTRIBUTING.md](CONTRIBUTING.md).

## License

Zenolith is free software under the [GNU General Public License 3.0 or later](LICENSE). The icons
are licensed under [CC BY-SA 4.0](https://creativecommons.org/licenses/by-sa/4.0/).

Plugins may use any license: the plugin SDK in [`sdk/`](sdk/) is under the MIT license, and the
[plugin exception](PLUGIN-EXCEPTION.md) allows Zenolith to load plugins that use only that SDK.
