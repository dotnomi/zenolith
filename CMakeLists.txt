# SPDX-License-Identifier: GPL-3.0-or-later
cmake_minimum_required(VERSION 3.28)

# Single place for the names and the app ID.
# Everything else is derived from here.
#   ZEN_PROJECT_NAME     display name (window, menus, software center)
#   ZEN_EXECUTABLE_NAME  technical name: program, packages, config and data folders
set(ZEN_PROJECT_NAME "Zenolith")
set(ZEN_EXECUTABLE_NAME "zenolith")
set(ZEN_APP_ID "io.github.dotnomi.zenolith")
set(ZEN_HOMEPAGE "https://github.com/DotNomi/zenolith")
set(ZEN_DEVELOPER_ID "io.github.dotnomi")

project(Zenolith
    DESCRIPTION "Native, open-source image editor for Linux"
    LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
# No C++20 modules in use: module scanning off, otherwise CMake >= 3.28 with Clang requires the
# clang-scan-deps tool.
set(CMAKE_CXX_SCAN_FOR_MODULES OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

option(ZEN_BUILD_TESTS "Build the tests" ON)
option(ZEN_BUILD_TOOLS "Build the zen-golden test tool (image comparison)" ON)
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

# Version YEAR.MONTH.NUMBER (tools/scripts/version.py): month of the commit and count of commits,
# or the VERSION file of a source tarball. Suffix: -dev for own builds, -nightly for nightly
# builds, empty for releases.
set(ZEN_VERSION_SUFFIX "-dev" CACHE STRING "Suffix appended to the version number: -dev, -nightly, or empty for releases")
execute_process(COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tools/scripts/version.py"
                OUTPUT_VARIABLE ZEN_VERSION_NUMBER OUTPUT_STRIP_TRAILING_WHITESPACE
                ERROR_VARIABLE version_error RESULT_VARIABLE version_result)
if(NOT version_result EQUAL 0)
    message(FATAL_ERROR "Version could not be determined: ${version_error}")
endif()
if(ZEN_VERSION_SUFFIX STREQUAL "-nightly")
    # Nightly builds have no version number: they are a state of main, named after its commit
    # (nightly-<commit>). Source tarballs without Git history carry the commit in a COMMIT file.
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/COMMIT")
        file(STRINGS "${CMAKE_CURRENT_SOURCE_DIR}/COMMIT" ZEN_COMMIT LIMIT_COUNT 1)
    else()
        execute_process(COMMAND git -C "${CMAKE_CURRENT_SOURCE_DIR}" rev-parse HEAD
                        OUTPUT_VARIABLE ZEN_COMMIT OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
    endif()
    if(NOT ZEN_COMMIT MATCHES "^[0-9a-f][0-9a-f][0-9a-f][0-9a-f][0-9a-f][0-9a-f][0-9a-f]")
        message(FATAL_ERROR "Nightly build: commit unknown (no Git checkout and no COMMIT file)")
    endif()
    string(SUBSTRING "${ZEN_COMMIT}" 0 7 ZEN_COMMIT_SHORT)
    set(ZEN_VERSION "nightly-${ZEN_COMMIT_SHORT}")
else()
    set(ZEN_VERSION "${ZEN_VERSION_NUMBER}${ZEN_VERSION_SUFFIX}")
endif()
message(STATUS "Zenolith version ${ZEN_VERSION}")
# A new commit changes the version: configure again after every commit or checkout.
execute_process(COMMAND git -C "${CMAKE_CURRENT_SOURCE_DIR}" rev-parse --absolute-git-dir
                OUTPUT_VARIABLE git_dir OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
if(git_dir AND EXISTS "${git_dir}/logs/HEAD")
    set(ZEN_GIT_HEAD_LOG "${git_dir}/logs/HEAD") # changes with every commit (changelog commit ids)
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${ZEN_GIT_HEAD_LOG}")
endif()

if(ZEN_BUILD_TESTS)
    enable_testing()
    find_package(Qt6 REQUIRED COMPONENTS Test)
endif()

# Desktop integration (package installation; also used as a resource for "Register with system"
# in the portable builds, see zen/ui/DesktopIntegration.h)
include(GNUInstallDirs)
configure_file(packaging/linux/app.desktop.in "${CMAKE_CURRENT_BINARY_DIR}/${ZEN_APP_ID}.desktop" @ONLY)
install(FILES "${CMAKE_CURRENT_BINARY_DIR}/${ZEN_APP_ID}.desktop"
        DESTINATION "${CMAKE_INSTALL_DATADIR}/applications")
# LNX-01/02: .pdn file type, thumbnails in the file manager, application icon
configure_file(packaging/linux/app.mime.xml.in "${CMAKE_CURRENT_BINARY_DIR}/${ZEN_APP_ID}.xml" COPYONLY)
configure_file(packaging/linux/app.thumbnailer.in "${CMAKE_CURRENT_BINARY_DIR}/${ZEN_APP_ID}.thumbnailer" @ONLY)
install(FILES "${CMAKE_CURRENT_BINARY_DIR}/${ZEN_APP_ID}.xml" DESTINATION "${CMAKE_INSTALL_DATADIR}/mime/packages")
install(FILES "${CMAKE_CURRENT_BINARY_DIR}/${ZEN_APP_ID}.thumbnailer" DESTINATION "${CMAKE_INSTALL_DATADIR}/thumbnailers")
# Release date (honors SOURCE_DATE_EPOCH for reproducible packages)
string(TIMESTAMP ZEN_RELEASE_DATE "%Y-%m-%d" UTC)
if(ZEN_VERSION_SUFFIX STREQUAL "")
    set(ZEN_RELEASE_TYPE "stable")
else()
    set(ZEN_RELEASE_TYPE "development")
endif()
configure_file(packaging/linux/app.metainfo.xml.in "${CMAKE_CURRENT_BINARY_DIR}/${ZEN_APP_ID}.metainfo.xml" @ONLY)
install(FILES "${CMAKE_CURRENT_BINARY_DIR}/${ZEN_APP_ID}.metainfo.xml" DESTINATION "${CMAKE_INSTALL_DATADIR}/metainfo")
install(FILES packaging/linux/icons/app.svg DESTINATION "${CMAKE_INSTALL_DATADIR}/icons/hicolor/scalable/apps"
        RENAME "${ZEN_APP_ID}.svg")
# Smaller versions of the logo: medium 32–48 px, small 16–24 px
foreach(size 32 48)
    install(FILES packaging/linux/icons/app-medium.svg
            DESTINATION "${CMAKE_INSTALL_DATADIR}/icons/hicolor/${size}x${size}/apps" RENAME "${ZEN_APP_ID}.svg")
endforeach()
foreach(size 16 22 24)
    install(FILES packaging/linux/icons/app-small.svg
            DESTINATION "${CMAKE_INSTALL_DATADIR}/icons/hicolor/${size}x${size}/apps" RENAME "${ZEN_APP_ID}.svg")
endforeach()

add_subdirectory(src)

if(ZEN_BUILD_TOOLS)
    add_subdirectory(tests/zen-golden)
endif()

if(ZEN_BUILD_TESTS)
    add_subdirectory(tests)
endif()
