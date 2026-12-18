# SPDX-License-Identifier: GPL-3.0-or-later
cmake_minimum_required(VERSION 3.28)

# Single place for the name and the app ID. Both are placeholders until the name is decided
# (P0-NAME). Everything else is derived from here.
set(ZEN_PROJECT_NAME "Zenolith")
set(ZEN_APP_ID "io.github.dotnomi.zenolith")

project(Zenolith
    VERSION 0.2.0
    DESCRIPTION "Native, open-source image editor for Linux"
    LANGUAGES C CXX)

string(TOLOWER "${ZEN_PROJECT_NAME}" ZEN_EXECUTABLE_NAME)

# Pre-release until the phase is complete: 0.2.0-dev = on the way to 0.2.
set(ZEN_VERSION_SUFFIX "-dev" CACHE STRING "Suffix appended to the version number, e.g. -dev, or empty for releases")
set(ZEN_VERSION "${PROJECT_VERSION}${ZEN_VERSION_SUFFIX}")

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
# No C++20 modules in use: module scanning off, otherwise CMake >= 3.28 with Clang requires the
# clang-scan-deps tool.
set(CMAKE_CXX_SCAN_FOR_MODULES OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

option(ZEN_BUILD_TESTS "Build the tests" ON)
option(ZEN_BUILD_TOOLS "Build the developer tools (zen-golden)" ON)
option(ZEN_WARNINGS_AS_ERRORS "Treat warnings as errors (CI)" OFF)
set(ZEN_SANITIZE "" CACHE STRING "Sanitizers, e.g. address;undefined")

list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/cmake")
include(ZenCompilerOptions)

# The target is Qt 6.8 LTS. Qt 6.4 is the minimum so that development on Ubuntu 24.04 works
# without an additional Qt installation. No code may require Qt > 6.4 as long as this limit
# applies.
find_package(Qt6 6.4 REQUIRED COMPONENTS Core Gui Widgets Network PrintSupport DBus)
qt_standard_project_setup()

find_package(PNG REQUIRED)
find_package(JPEG REQUIRED)
find_package(Python3 REQUIRED COMPONENTS Interpreter)

if(ZEN_BUILD_TESTS)
    enable_testing()
    find_package(Qt6 REQUIRED COMPONENTS Test)
endif()

add_subdirectory(src)

if(ZEN_BUILD_TOOLS)
    add_subdirectory(tests/zen-golden)
endif()

if(ZEN_BUILD_TESTS)
    add_subdirectory(tests)
endif()

include(GNUInstallDirs)
configure_file(packaging/linux/app.desktop.in "${CMAKE_CURRENT_BINARY_DIR}/${ZEN_APP_ID}.desktop" @ONLY)
install(FILES "${CMAKE_CURRENT_BINARY_DIR}/${ZEN_APP_ID}.desktop"
        DESTINATION "${CMAKE_INSTALL_DATADIR}/applications")
# LNX-01/02: .pdn file type, thumbnails in the file manager, application icon
configure_file(packaging/linux/app.mime.xml.in "${CMAKE_CURRENT_BINARY_DIR}/${ZEN_APP_ID}.xml" COPYONLY)
configure_file(packaging/linux/app.thumbnailer.in "${CMAKE_CURRENT_BINARY_DIR}/${ZEN_APP_ID}.thumbnailer" @ONLY)
install(FILES "${CMAKE_CURRENT_BINARY_DIR}/${ZEN_APP_ID}.xml" DESTINATION "${CMAKE_INSTALL_DATADIR}/mime/packages")
install(FILES "${CMAKE_CURRENT_BINARY_DIR}/${ZEN_APP_ID}.thumbnailer" DESTINATION "${CMAKE_INSTALL_DATADIR}/thumbnailers")
install(FILES packaging/linux/icons/app.svg DESTINATION "${CMAKE_INSTALL_DATADIR}/icons/hicolor/scalable/apps"
        RENAME "${ZEN_APP_ID}.svg")
