# SPDX-License-Identifier: GPL-3.0-or-later
# Tests with Qt Test. Catch2 is the target for core tests once it is
# available as a dependency; until then all tests run on Qt Test.
function(zen_add_test name)
    cmake_parse_arguments(ARG "" "" "SOURCES;LIBS" ${ARGN})
    add_executable(${name} ${ARG_SOURCES})
    target_link_libraries(${name} PRIVATE ${ARG_LIBS} Qt6::Test)
    target_compile_definitions(${name} PRIVATE ZEN_TEST_DATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/data")
    zen_configure_target(${name})
    add_test(NAME ${name} COMMAND ${name})
    set_tests_properties(${name} PROPERTIES ENVIRONMENT
        "QT_QPA_PLATFORM=offscreen;LSAN_OPTIONS=suppressions=${CMAKE_CURRENT_SOURCE_DIR}/lsan.supp")
endfunction()

zen_add_test(tst_core SOURCES unit/tst_core.cpp LIBS zen_core)
zen_add_test(tst_io SOURCES unit/tst_io.cpp LIBS zen_io zen_core)
if(ZEN_JXR_READS_XMP)
    target_compile_definitions(tst_io PRIVATE ZEN_JXR_READS_XMP)
endif()
zen_add_test(tst_tools SOURCES unit/tst_tools.cpp LIBS zen_tools)
zen_add_test(tst_plugins SOURCES unit/tst_plugins.cpp LIBS zen_plugins zenolith_plugin ${CMAKE_DL_LIBS})
# Test plugins: one source, one variant per define (tests/plugins/test_plugin.c).
foreach(variant GOOD FAILING NO_QUERY NEWER INTERNAL UNKNOWN CRASH)
    string(TOLOWER "${variant}" name)
    add_library(tst_plugin_${name} MODULE plugins/test_plugin.c)
    target_compile_definitions(tst_plugin_${name} PRIVATE TEST_${variant})
    target_link_libraries(tst_plugin_${name} PRIVATE zenolith_plugin)
    set_target_properties(tst_plugin_${name} PROPERTIES PREFIX "" OUTPUT_NAME "${name}"
        LIBRARY_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/plugins")
    add_dependencies(tst_plugins tst_plugin_${name})
endforeach()

# A plugin that uses every part of the API (tests/plugins/full_plugin.c).
add_library(tst_plugin_full MODULE plugins/full_plugin.c)
target_link_libraries(tst_plugin_full PRIVATE zenolith_plugin)
set_target_properties(tst_plugin_full PROPERTIES PREFIX "" OUTPUT_NAME "full" C_STANDARD 11
    LIBRARY_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/plugins")
target_compile_options(tst_plugin_full PRIVATE -Wall -Wextra -Wpedantic -Werror)
add_dependencies(tst_plugins tst_plugin_full)
target_include_directories(tst_plugins PRIVATE plugins)
target_compile_definitions(tst_plugins PRIVATE ZEN_TEST_PLUGINS="${CMAKE_CURRENT_BINARY_DIR}/plugins")
zen_add_test(tst_effects SOURCES unit/tst_effects.cpp LIBS zen_effects)
zen_add_test(tst_ui SOURCES ui/tst_ui.cpp LIBS zen_ui zenolith_plugin OpenSSL::Crypto ${CMAKE_DL_LIBS})
zen_add_test(tst_update SOURCES unit/tst_update.cpp LIBS zen_ui OpenSSL::Crypto)

# Golden image tool: identical images must pass, differing ones must fail.
if(ZEN_BUILD_TOOLS)
    add_test(NAME zen_golden_self COMMAND zen-golden "${PROJECT_SOURCE_DIR}/tests/data/golden-a.png"
                                                    "${PROJECT_SOURCE_DIR}/tests/data/golden-a.png")
    add_test(NAME zen_golden_detects_difference
             COMMAND zen-golden "${PROJECT_SOURCE_DIR}/tests/data/golden-a.png"
                               "${PROJECT_SOURCE_DIR}/tests/data/golden-b.png")
    set_tests_properties(zen_golden_detects_difference PROPERTIES WILL_FAIL TRUE)
endif()

# Translations complete? (texts collected like tools/scripts/update_translations.py)
find_package(Python3 COMPONENTS Interpreter)
if(Python3_Interpreter_FOUND)
    add_test(NAME translations_complete
             COMMAND Python3::Interpreter "${PROJECT_SOURCE_DIR}/tools/scripts/update_translations.py" --check de)
    # Logo (SVG + C++ geometry) matches the generator – only where the generator script exists locally
    if(EXISTS "${PROJECT_SOURCE_DIR}/tools/scripts/gen_logo.py")
        add_test(NAME logo_generated
                 COMMAND Python3::Interpreter "${PROJECT_SOURCE_DIR}/tools/scripts/gen_logo.py" --check)
    endif()
    add_test(NAME app_icons_recognized
             COMMAND Python3::Interpreter "${PROJECT_SOURCE_DIR}/tools/scripts/check_icons.py")
    add_test(NAME changelog_page
             COMMAND Python3::Interpreter "${PROJECT_SOURCE_DIR}/tools/scripts/changelog.py" page unreleased
                     --repo owner/zenolith --sha 0123456789abcdef0123456789abcdef01234567)
    set_tests_properties(changelog_page PROPERTIES PASS_REGULAR_EXPRESSION "## Install")
    # SHELL-16: real crashes leave a report zip (AddressSanitizer has its own crash handler)
    if(NOT "address" IN_LIST ZEN_SANITIZE)
        add_test(NAME crash_report
                 COMMAND Python3::Interpreter "${CMAKE_CURRENT_SOURCE_DIR}/crash_report.py" $<TARGET_FILE:zen_app>
                         $<TARGET_FILE:tst_plugin_crash>)
    endif()
    # Plugin API: definition complete, header generated from it, nothing broken since the last release
    add_test(NAME plugin_api
             COMMAND Python3::Interpreter "${PROJECT_SOURCE_DIR}/tools/scripts/plugin_api.py" check --last-release)
    add_test(NAME plugin_api_rules COMMAND Python3::Interpreter "${CMAKE_CURRENT_SOURCE_DIR}/plugin_api_rules.py")
    add_test(NAME changelog_valid
             COMMAND Python3::Interpreter "${PROJECT_SOURCE_DIR}/tools/scripts/changelog.py" check)
endif()

# Settings → Plugins shows real test plugins.
add_dependencies(tst_ui tst_plugin_good tst_plugin_failing tst_plugin_newer tst_plugin_full)
target_include_directories(tst_ui PRIVATE plugins)
target_compile_definitions(tst_ui PRIVATE ZEN_TEST_PLUGINS="${CMAKE_CURRENT_BINARY_DIR}/plugins")

# The example of the SDK, built with the SDK's CMake helper (as a plugin author would).
include("${PROJECT_SOURCE_DIR}/sdk/cmake/ZenolithPlugin.cmake")
zenolith_add_plugin(tst_example_hello
    SOURCES "${PROJECT_SOURCE_DIR}/sdk/examples/hello/src/hello.c"
    MANIFEST "${PROJECT_SOURCE_DIR}/sdk/examples/hello/manifest.json"
    TRANSLATIONS "${PROJECT_SOURCE_DIR}/sdk/examples/hello/translations"
    ICONS "${PROJECT_SOURCE_DIR}/sdk/examples/hello/icons")
target_compile_options(tst_example_hello PRIVATE -Wall -Wextra -Wpedantic -Werror)
add_dependencies(tst_plugins tst_example_hello)
add_dependencies(tst_ui tst_example_hello)
find_package(Python3 COMPONENTS Interpreter)
foreach(test tst_plugins tst_ui)
    target_compile_definitions(${test} PRIVATE
        ZEN_EXAMPLE_FOLDER="${CMAKE_CURRENT_BINARY_DIR}/org.example.hello"
        ZEN_ZENPLUGIN_TOOL="${PROJECT_SOURCE_DIR}/sdk/tools/zenplugin.py"
        ZEN_PYTHON="${Python3_EXECUTABLE}")
endforeach()
