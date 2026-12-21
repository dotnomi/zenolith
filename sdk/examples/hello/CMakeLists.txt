# SPDX-License-Identifier: MIT
cmake_minimum_required(VERSION 3.16)
project(hello_plugin C)

# The SDK: two folders up in the source tree, or wherever it was unpacked.
set(ZENOLITH_SDK_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../.." CACHE PATH "Folder of the Zenolith plugin SDK")
include("${ZENOLITH_SDK_DIR}/cmake/ZenolithPlugin.cmake")

zenolith_add_plugin(hello
    SOURCES src/hello.c
    MANIFEST manifest.json
    TRANSLATIONS translations
    ICONS icons)
if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(hello PRIVATE -Wall -Wextra -Wpedantic)
endif()
