# SPDX-License-Identifier: GPL-3.0-or-later
# File formats without a Qt dependency.
find_package(ZLIB REQUIRED)

add_library(zen_io STATIC
    zen/io/BmpFileType.cpp
    zen/io/FileAccess.cpp zen/io/FileAccess.h
    zen/io/FileType.cpp zen/io/FileType.h
    zen/io/FileTypeRegistry.cpp zen/io/FileTypeRegistry.h
    zen/io/JpegFileType.cpp
    zen/io/Nrbf.cpp zen/io/Nrbf.h
    zen/io/PaletteFile.cpp zen/io/PaletteFile.h
    zen/io/PdnFileType.cpp
    zen/io/PngFileType.cpp
)
target_include_directories(zen_io PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(zen_io PUBLIC zen_core PRIVATE PNG::PNG JPEG::JPEG ZLIB::ZLIB)
zen_configure_target(zen_io)
