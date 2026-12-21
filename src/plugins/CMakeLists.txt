# SPDX-License-Identifier: GPL-3.0-or-later
# Plugins: libzenolith-plugin (the functions plugins call, generated from sdk/api/plugin-api.json)
# and zen_plugins (finding, checking and loading plugins).
set(api_json "${PROJECT_SOURCE_DIR}/sdk/api/plugin-api.json")
set(generator "${PROJECT_SOURCE_DIR}/tools/scripts/plugin_api.py")
set(generated "${CMAKE_CURRENT_BINARY_DIR}/generated")
# Deprecations count the releases in changelog/<version>/: configure again when one is added.
file(GLOB release_dirs LIST_DIRECTORIES true CONFIGURE_DEPENDS "${PROJECT_SOURCE_DIR}/changelog/*")
add_custom_command(
    OUTPUT "${generated}/exports.c" "${generated}/exports.map" "${generated}/host_table.h" "${generated}/api_data.cpp"
    COMMAND Python3::Interpreter "${generator}" generate "${generated}"
    DEPENDS "${api_json}" "${generator}"
    COMMENT "Generating the plugin API from sdk/api/plugin-api.json")

# The library plugins link against (-lzenolith-plugin). Its symbols carry the version
# ZENOLITH_PLUGIN_<major>; only the functions of the API are exported.
file(READ "${api_json}" api_file_contents)
string(JSON api_major GET "${api_file_contents}" major)
string(JSON api_minor GET "${api_file_contents}" minor)
add_library(zenolith_plugin SHARED "${generated}/exports.c")
set_target_properties(zenolith_plugin PROPERTIES
    OUTPUT_NAME zenolith-plugin
    VERSION "${api_major}.${api_minor}.0"
    SOVERSION "${api_major}"
    C_STANDARD 11
    C_VISIBILITY_PRESET default
    LINK_DEPENDS "${generated}/exports.map")
target_include_directories(zenolith_plugin PUBLIC "${PROJECT_SOURCE_DIR}/sdk/include" PRIVATE "${generated}")
target_link_options(zenolith_plugin PRIVATE "-Wl,--version-script=${generated}/exports.map" -Wl,--no-undefined)
if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(zenolith_plugin PRIVATE -Wall -Wextra -Wpedantic $<$<BOOL:${ZEN_WARNINGS_AS_ERRORS}>:-Werror>)
endif()
# Private to Zenolith and its plugins: in <libdir>/zenolith next to the plugins folder, not in the
# system's library path. Plugins find it because Zenolith has loaded it before them.
install(TARGETS zenolith_plugin LIBRARY DESTINATION "${CMAKE_INSTALL_LIBDIR}/${ZEN_EXECUTABLE_NAME}" NAMELINK_SKIP)

find_package(ZLIB REQUIRED)
add_library(zen_plugins STATIC
    zen/plugins/ApiData.h
    zen/plugins/Contributions.cpp zen/plugins/Contributions.h
    zen/plugins/HostCommands.cpp
    zen/plugins/Host.h
    zen/plugins/HostDocuments.cpp
    zen/plugins/HostEffects.cpp
    zen/plugins/HostFormats.cpp
    zen/plugins/HostTools.cpp
    zen/plugins/ElfImports.cpp zen/plugins/ElfImports.h
    zen/plugins/PluginManager.cpp zen/plugins/PluginManager.h
    zen/plugins/PluginPackage.cpp zen/plugins/PluginPackage.h
    "${generated}/api_data.cpp"
    "${generated}/host_table.h")
# The generated host table is public: zen_ui fills in the functions of the user interface.
target_include_directories(zen_plugins PUBLIC ${CMAKE_CURRENT_SOURCE_DIR} "${generated}" "${PROJECT_SOURCE_DIR}/sdk/include")
target_link_libraries(zen_plugins PUBLIC zen_effects zen_io zen_tools zen_core Qt6::Core PRIVATE zenolith_plugin ZLIB::ZLIB ${CMAKE_DL_LIBS})
target_compile_definitions(zen_plugins PRIVATE
    ZEN_PLUGIN_SYSTEM_DIR="${CMAKE_INSTALL_FULL_LIBDIR}/${ZEN_EXECUTABLE_NAME}/plugins"
    ZEN_PLUGIN_TECHNICAL_NAME="${ZEN_EXECUTABLE_NAME}"
    ZEN_PLUGIN_PROJECT_NAME="${ZEN_PROJECT_NAME}"
    ZEN_PLUGIN_HOST_VERSION="${ZEN_VERSION}")
zen_configure_target(zen_plugins)

# The plugin SDK on its own (sdk/ with the MIT license text): cmake --build … --target plugin_sdk
set(sdk_name "zenolith-plugin-sdk-${api_major}.${api_minor}")
add_custom_target(plugin_sdk
    COMMAND ${CMAKE_COMMAND} -E rm -rf "${sdk_name}"
    COMMAND ${CMAKE_COMMAND} -E copy_directory "${PROJECT_SOURCE_DIR}/sdk" "${sdk_name}"
    COMMAND ${CMAKE_COMMAND} -E copy "${PROJECT_SOURCE_DIR}/LICENSES/MIT.txt" "${sdk_name}/LICENSE"
    COMMAND ${CMAKE_COMMAND} -E tar cfz "${sdk_name}.tar.gz" "${sdk_name}"
    WORKING_DIRECTORY "${CMAKE_BINARY_DIR}"
    COMMENT "Packing ${sdk_name}.tar.gz"
    VERBATIM)
