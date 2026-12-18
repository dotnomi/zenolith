# SPDX-License-Identifier: GPL-3.0-or-later
# File formats without a Qt dependency.
find_package(ZLIB REQUIRED)
find_package(PkgConfig REQUIRED)
pkg_check_modules(TIFF REQUIRED IMPORTED_TARGET libtiff-4)
pkg_check_modules(WEBP REQUIRED IMPORTED_TARGET libwebp libwebpdemux libwebpmux)

add_library(zen_io STATIC
    zen/io/Bc7Tables.h
    zen/io/Bcn.cpp zen/io/Bcn.h
    zen/io/BmpFileType.cpp
    zen/io/DdsFileType.cpp
    zen/io/FileAccess.cpp zen/io/FileAccess.h
    zen/io/FileType.cpp zen/io/FileType.h
    zen/io/FileTypeRegistry.cpp zen/io/FileTypeRegistry.h
    zen/io/GifFileType.cpp
    zen/io/JpegFileType.cpp
    zen/io/Nrbf.cpp zen/io/Nrbf.h
    zen/io/PaletteFile.cpp zen/io/PaletteFile.h
    zen/io/PdnFileType.cpp
    zen/io/PngFileType.cpp
    zen/io/SaveOptions.cpp zen/io/SaveOptions.h
    zen/io/TgaFileType.cpp
    zen/io/Thumbnail.cpp zen/io/Thumbnail.h
    zen/io/TiffFileType.cpp
    zen/io/WebpFileType.cpp
)
target_include_directories(zen_io PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(zen_io PUBLIC zen_core PRIVATE PNG::PNG JPEG::JPEG ZLIB::ZLIB PkgConfig::TIFF PkgConfig::WEBP)
zen_configure_target(zen_io)
