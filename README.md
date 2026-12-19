<img src="packaging/linux/icons/app.svg" width="96" alt="Zenolith logo: an ensō with a stone" align="right">

# Zenolith

A fast, native image editor for Linux with the familiar Paint.NET workflow: layers, selections,
adjustments, effects and `.pdn` files.

> [!NOTE]
> Zenolith is an independent project and is not affiliated with dotPDN LLC. Paint.NET is a
> trademark of dotPDN LLC. Zenolith is written from scratch; all code, icons and graphics are
> original work.

<picture>
  <source media="(prefers-color-scheme: dark)" srcset=".github/images/main-window-dark.png">
  <img src=".github/images/main-window-light.png" alt="Zenolith main window with an image open">
</picture>

## Status

**Early development, no stable release yet.** Most of the editor already works:

- **Images and layers:** multiple images in tabs, layers with all 14 blend modes, layer
  properties, history with unlimited undo, crash recovery.
- **Tools:** all selection tools and modes, move selection and selected pixels (rotate, scale),
  paintbrush, pencil, eraser, paint bucket, gradient, line/curve, 29 shapes, text, clone stamp,
  recolor, color picker, zoom and pan.
- **Adjustments and effects:** all 13 adjustments and 48 effects of the original, with live preview
  on the canvas.
- **File formats:** PDN (with layers), PNG, JPEG, BMP, GIF, TIFF, TGA, WebP and DDS, with the same
  save options as the original. Color profiles, EXIF and XMP are preserved.
- **Desktop integration:** light and dark theme following the system, drag and drop, printing,
  scanning (SANE), thumbnails for `.pdn` files, HiDPI, pen pressure, English and German UI.

Still missing before 1.0: HEIC, AVIF, JPEG XL and JPEG XR; checking every effect pixel by pixel
against the original; packages (AppImage, PPA, AUR). After 1.0, a plugin API is planned.

## Build from source

On Ubuntu 24.04 and derivatives (e.g. Zorin OS 18), the system packages are enough:

```bash
sudo apt install cmake ninja-build g++ pkgconf qt6-base-dev libpng-dev libjpeg-turbo8-dev zlib1g-dev libtiff-dev libwebp-dev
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

Useful options: `--theme light|dark|system`, `--system-titlebar` (use the system title bar),
`--new-instance` (always open a new window). Other presets: `release`, `asan` (AddressSanitizer and
UBSan), `ci-gcc`, `ci-clang`.

**Portable single file** (for trying Zenolith on other machines without installing it):

```bash
packaging/linux/portable/make-portable.sh
```

This creates `build/portable/Zenolith-<version>-x86_64`, a regular program you can start with a
double click. It contains Zenolith, Qt and the other libraries that are not part of a standard
system; graphics drivers, glibc, X11/Wayland and GTK come from the system.

## Reporting bugs

Please open an [issue](https://github.com/dotnomi/zenolith/issues) with the Zenolith version
(**Help → About**), your distribution and the steps that lead to the problem. A small image that
shows it helps a lot.

## How it's made

Zenolith is developed by DotNomi with the help of AI (Claude by Anthropic). The AI writes code
alongside me; direction, design and decisions are mine, and I review every change before it lands.
Unit tests, UI tests, image comparison tests and sanitizer runs back this up.

## Contributing

Bug reports, ideas and translations are very welcome. For code changes, please open an issue first.
See [CONTRIBUTING.md](CONTRIBUTING.md).

## License

Zenolith is free software under the [GNU General Public License 3.0 or later](LICENSE). The icons
are licensed under [CC BY-SA 4.0](https://creativecommons.org/licenses/by-sa/4.0/).
