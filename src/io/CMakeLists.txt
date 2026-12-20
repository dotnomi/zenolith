# SPDX-License-Identifier: GPL-3.0-or-later
# File formats without a Qt dependency.
find_package(ZLIB REQUIRED)
find_package(PkgConfig REQUIRED)
pkg_check_modules(TIFF REQUIRED IMPORTED_TARGET libtiff-4)
pkg_check_modules(WEBP REQUIRED IMPORTED_TARGET libwebp libwebpdemux libwebpmux)
# Newer formats are optional: without the library the format is left out.
pkg_check_modules(HEIF IMPORTED_TARGET libheif>=1.16)
pkg_check_modules(JXL IMPORTED_TARGET libjxl>=0.7 libjxl_threads>=0.7)
pkg_check_modules(JXR IMPORTED_TARGET libjxr)
if(NOT JXR_FOUND)
    # Some distributions ship jxrlib without a pkg-config file
    find_path(JXR_INCLUDE_DIR JXRGlue.h PATH_SUFFIXES jxrlib libjxr/glue)
    find_library(JXR_GLUE_LIBRARY jxrglue)
    find_library(JXR_CODEC_LIBRARY jpegxr)
    if(JXR_INCLUDE_DIR AND JXR_GLUE_LIBRARY AND JXR_CODEC_LIBRARY)
        add_library(PkgConfig::JXR INTERFACE IMPORTED)
        target_include_directories(PkgConfig::JXR INTERFACE ${JXR_INCLUDE_DIR})
        target_link_libraries(PkgConfig::JXR INTERFACE ${JXR_GLUE_LIBRARY} ${JXR_CODEC_LIBRARY})
        target_compile_definitions(PkgConfig::JXR INTERFACE __ANSI__ DISABLE_PERF_MEASUREMENT)
        set(JXR_FOUND TRUE)
    endif()
endif()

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

foreach(format HEIF JXL JXR)
    if(${format}_FOUND)
        message(STATUS "File format ${format}: yes")
        target_link_libraries(zen_io PRIVATE PkgConfig::${format})
        target_compile_definitions(zen_io PRIVATE ZEN_WITH_${format})
    else()
        message(STATUS "File format ${format}: no (library not found)")
    endif()
endforeach()
if(HEIF_FOUND)
    target_sources(zen_io PRIVATE zen/io/HeifFileType.cpp)
endif()
if(JXL_FOUND)
    target_sources(zen_io PRIVATE zen/io/JxlFileType.cpp)
endif()
if(JXR_FOUND)
    target_sources(zen_io PRIVATE zen/io/JxrFileType.cpp)
    # Older jxrlib releases (Fedora 43) cannot read XMP: the image then opens without it.
    include(CheckCXXSourceCompiles)
    set(CMAKE_REQUIRED_LIBRARIES PkgConfig::JXR)
    check_cxx_source_compiles([[
        #include <JXRGlue.h>
        int main() { U32 size = 0; return PKImageDecode_GetXMPMetadata_WMP(nullptr, nullptr, &size); }
    ]] ZEN_JXR_READS_XMP)
    unset(CMAKE_REQUIRED_LIBRARIES)
    if(ZEN_JXR_READS_XMP)
        target_compile_definitions(zen_io PRIVATE ZEN_JXR_READS_XMP)
    endif()
endif()
