# SPDX-License-Identifier: MIT
# CMake helpers for Zenolith plugins.
#
#   include(ZenolithPlugin.cmake)    # from the SDK's cmake/ folder
#   zenolith_add_plugin(hello
#       SOURCES hello.c
#       MANIFEST manifest.json
#       [TRANSLATIONS translations] [ICONS icons])
#
# Builds <target> as a plugin and lays out a ready plugin folder in
# ${CMAKE_CURRENT_BINARY_DIR}/<id>/ (manifest.json, lib/<architecture>/<library>, translations/,
# icons/). Copy that folder into a plugin folder of Zenolith, or start Zenolith with
# ZEN_PLUGIN_PATH pointing at its parent. If Python 3 is found, the target <target>_package
# packs it into <id>-<version>.zenplugin.
#
# Plugins do not link against Zenolith: the functions of the API come from the running Zenolith.

cmake_minimum_required(VERSION 3.16)

set(ZENOLITH_SDK_DIR "${CMAKE_CURRENT_LIST_DIR}/.." CACHE PATH "Folder of the Zenolith plugin SDK")

function(_zenolith_architecture out)
    # The same names Zenolith uses for lib/<architecture>/ (ELF machine types).
    set(arch "${CMAKE_SYSTEM_PROCESSOR}")
    if(arch MATCHES "^(x86_64|AMD64|amd64)$")
        set(arch "x86_64")
    elseif(arch MATCHES "^(aarch64|arm64|ARM64)$")
        set(arch "aarch64")
    elseif(arch MATCHES "^(i.86|x86)$")
        set(arch "i386")
    elseif(arch MATCHES "^arm")
        set(arch "arm")
    elseif(arch MATCHES "^riscv64")
        set(arch "riscv64")
    endif()
    set(${out} "${arch}" PARENT_SCOPE)
endfunction()

function(zenolith_add_plugin target)
    cmake_parse_arguments(ZP "" "MANIFEST;TRANSLATIONS;ICONS" "SOURCES" ${ARGN})
    if(NOT ZP_SOURCES OR NOT ZP_MANIFEST)
        message(FATAL_ERROR "zenolith_add_plugin(${target}): SOURCES and MANIFEST are required")
    endif()
    get_filename_component(manifest "${ZP_MANIFEST}" ABSOLUTE)
    file(READ "${manifest}" manifest_json)
    string(JSON plugin_id GET "${manifest_json}" id)
    string(JSON plugin_version GET "${manifest_json}" version)
    string(JSON plugin_library GET "${manifest_json}" library)
    _zenolith_architecture(arch)
    set(folder "${CMAKE_CURRENT_BINARY_DIR}/${plugin_id}")

    add_library(${target} MODULE ${ZP_SOURCES})
    target_include_directories(${target} PRIVATE "${ZENOLITH_SDK_DIR}/include")
    set_target_properties(${target} PROPERTIES
        PREFIX ""
        SUFFIX ""
        OUTPUT_NAME "${plugin_library}"
        C_VISIBILITY_PRESET hidden
        CXX_VISIBILITY_PRESET hidden
        LIBRARY_OUTPUT_DIRECTORY "${folder}/lib/${arch}")
    add_custom_command(TARGET ${target} POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different "${manifest}" "${folder}/manifest.json"
        VERBATIM)
    foreach(kind TRANSLATIONS ICONS)
        if(ZP_${kind})
            get_filename_component(source "${ZP_${kind}}" ABSOLUTE)
            string(TOLOWER "${kind}" name)
            add_custom_command(TARGET ${target} POST_BUILD
                COMMAND ${CMAKE_COMMAND} -E copy_directory "${source}" "${folder}/${name}"
                VERBATIM)
        endif()
    endforeach()

    find_package(Python3 COMPONENTS Interpreter QUIET)
    if(Python3_Interpreter_FOUND)
        set(package "${CMAKE_CURRENT_BINARY_DIR}/${plugin_id}-${plugin_version}.zenplugin")
        add_custom_target(${target}_package
            COMMAND Python3::Interpreter "${ZENOLITH_SDK_DIR}/tools/zenplugin.py" pack "${folder}" -o "${package}"
            DEPENDS ${target}
            BYPRODUCTS "${package}"
            VERBATIM)
    endif()
endfunction()
