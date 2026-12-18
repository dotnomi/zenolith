<img src="packaging/linux/icons/app.svg" width="96" alt="Zenolith logo: an ensō with a stone" align="right">

# Zenolith

A fast, native image editor for Linux with the familiar Paint.NET workflow: layers, selections,
adjustments, effects and `.pdn` files.

> [!NOTE]
> This is an independent project and is not affiliated with dotPDN LLC. Paint.NET is a trademark of
> dotPDN LLC. All code, icons and graphics are original work.

## Status

Early development, no release yet.

## Build from source

On Ubuntu 24.04 and derivatives, the system packages are enough (CMake, Ninja, a C++20 compiler, Qt 6
and the image libraries):

```bash
cmake --preset dev && cmake --build --preset dev
```

```bash
ctest --preset dev
```

## License

Free software under the [GNU General Public License 3.0 or later](LICENSE).
