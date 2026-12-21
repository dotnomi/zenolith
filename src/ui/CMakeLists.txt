# SPDX-License-Identifier: GPL-3.0-or-later
# User interface: theme from the design tokens, windows, bars, dialogs.
set(ZEN_UI_GENERATED "${CMAKE_CURRENT_BINARY_DIR}/generated")
set(ZEN_TOKENS_JSON "${CMAKE_CURRENT_SOURCE_DIR}/tokens.json")
set(ZEN_TOKENS_HEADER "${ZEN_UI_GENERATED}/zen/ui/Tokens.h")

# Design tokens (colors, metrics, font) → C++ header.
add_custom_command(
    OUTPUT "${ZEN_TOKENS_HEADER}"
    COMMAND Python3::Interpreter "${PROJECT_SOURCE_DIR}/tools/scripts/gen_tokens.py"
            "${ZEN_TOKENS_JSON}" "${ZEN_TOKENS_HEADER}"
    DEPENDS "${ZEN_TOKENS_JSON}" "${PROJECT_SOURCE_DIR}/tools/scripts/gen_tokens.py"
    COMMENT "Generating design tokens"
    VERBATIM)

# Changelog (changelog/) → data for Help → What's New
file(GLOB_RECURSE ZEN_CHANGELOG_FILES CONFIGURE_DEPENDS "${PROJECT_SOURCE_DIR}/changelog/*.md")
set(ZEN_CHANGELOG_CPP "${ZEN_UI_GENERATED}/zen/ui/ChangelogData.cpp")
add_custom_command(
    OUTPUT "${ZEN_CHANGELOG_CPP}"
    COMMAND Python3::Interpreter "${PROJECT_SOURCE_DIR}/tools/scripts/changelog.py" cpp "${ZEN_CHANGELOG_CPP}"
    DEPENDS ${ZEN_CHANGELOG_FILES} "${PROJECT_SOURCE_DIR}/tools/scripts/changelog.py" ${ZEN_GIT_HEAD_LOG}
    COMMENT "Generating changelog"
    VERBATIM)

# Updates: where the manifests of the channels are, and the keys that sign them
# (packaging/update-signing-keys.txt, tools/scripts/update_manifest.py)
set(ZEN_UPDATE_URL_RELEASE "${ZEN_HOMEPAGE}/releases/latest/download" CACHE STRING
    "Folder of update.json for the release channel (empty = no update check)")
set(ZEN_UPDATE_URL_NIGHTLY "${ZEN_HOMEPAGE}-nightly/releases/latest/download" CACHE STRING
    "Folder of update.json for the nightly channel (empty = no update check)")
set(update_keys_file "${PROJECT_SOURCE_DIR}/packaging/update-signing-keys.txt")
file(STRINGS "${update_keys_file}" update_keys REGEX "^[A-Za-z0-9+/]+=*$")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${update_keys_file}")
list(JOIN update_keys "\", \"" ZEN_UPDATE_KEYS)
set(ZEN_UPDATE_KEYS "\"${ZEN_UPDATE_KEYS}\"")
configure_file(zen/ui/BuildInfo.h.in "${ZEN_UI_GENERATED}/zen/ui/BuildInfo.h" @ONLY)

add_library(zen_ui STATIC
    "${ZEN_TOKENS_HEADER}"
    "${ZEN_CHANGELOG_CPP}"
    zen/ui/ActionCatalog.cpp zen/ui/ActionCatalog.h
    zen/ui/ColorEditor.cpp zen/ui/ColorEditor.h
    zen/ui/Dialogs.cpp zen/ui/Dialogs.h
    zen/ui/CrashReport.cpp zen/ui/CrashReport.h
    zen/ui/CurveEditors.cpp zen/ui/CurveEditors.h
    zen/ui/EffectDialog.cpp zen/ui/EffectDialog.h
    zen/ui/PluginUi.cpp zen/ui/PluginUi.h
    zen/ui/PluginRepositoryDialog.cpp zen/ui/PluginRepositoryDialog.h
    zen/ui/PluginSources.cpp zen/ui/PluginSources.h
    zen/ui/PropertyForm.cpp zen/ui/PropertyForm.h
    zen/ui/FieldWidgets.h
    zen/ui/Integration.cpp zen/ui/Integration.h
    zen/ui/LineIcon.cpp zen/ui/LineIcon.h
    zen/ui/LogoGeometry.h
    zen/ui/MainWindow.cpp zen/ui/MainWindow.h
    zen/ui/Panels.cpp zen/ui/Panels.h
    zen/ui/Settings.cpp zen/ui/Settings.h
    zen/ui/SettingsDialog.cpp zen/ui/SettingsDialog.h
    zen/ui/Shell.cpp zen/ui/Shell.h
    zen/ui/Theme.cpp zen/ui/Theme.h
    zen/ui/Translate.h
    zen/ui/Language.cpp zen/ui/Language.h
    zen/ui/DesktopIntegration.cpp zen/ui/DesktopIntegration.h
    zen/ui/Recovery.cpp zen/ui/Recovery.h
    zen/ui/DisplayProfile.cpp zen/ui/DisplayProfile.h
    zen/ui/Update.cpp zen/ui/Update.h
    zen/ui/UpdateDialog.cpp zen/ui/UpdateDialog.h
    zen/ui/WhatsNew.cpp zen/ui/WhatsNew.h
    zen/ui/Widgets.cpp zen/ui/Widgets.h
)
find_package(ZLIB REQUIRED)
target_link_libraries(zen_ui PRIVATE ZLIB::ZLIB OpenSSL::Crypto ${CMAKE_DL_LIBS})
target_include_directories(zen_ui PUBLIC ${CMAKE_CURRENT_SOURCE_DIR} ${ZEN_UI_GENERATED})
target_link_libraries(zen_ui PUBLIC zen_effects zen_render zen_io zen_tools zen_plugins zen_core Qt6::Widgets Qt6::Network Qt6::PrintSupport Qt6::DBus)
zen_configure_target(zen_ui)

# Line icons (SVG, 16 × 16, stroke currentColor).
file(GLOB ZEN_ICON_FILES RELATIVE "${PROJECT_SOURCE_DIR}/resources" CONFIGURE_DEPENDS
     "${PROJECT_SOURCE_DIR}/resources/icons/*.svg")
set(ZEN_ICON_PATHS "")
foreach(icon IN LISTS ZEN_ICON_FILES)
    list(APPEND ZEN_ICON_PATHS "${PROJECT_SOURCE_DIR}/resources/${icon}")
endforeach()
# Translations (.ts, read at runtime, see zen/ui/Language.cpp)
qt_add_resources(zen_ui "i18n"
    PREFIX "/"
    BASE "${PROJECT_SOURCE_DIR}"
    FILES "${PROJECT_SOURCE_DIR}/i18n/zenolith_de.ts")
qt_add_resources(zen_ui "icons"
    PREFIX "/"
    BASE "${PROJECT_SOURCE_DIR}/resources"
    FILES ${ZEN_ICON_PATHS})

# Files of the package installation for "Register with System" of the portable builds
set(ZEN_DESKTOP_FILES
    "${PROJECT_BINARY_DIR}/${ZEN_APP_ID}.desktop"
    "${PROJECT_BINARY_DIR}/${ZEN_APP_ID}.xml"
    "${PROJECT_BINARY_DIR}/${ZEN_APP_ID}.thumbnailer"
    "${PROJECT_SOURCE_DIR}/packaging/linux/icons/app.svg"
    "${PROJECT_SOURCE_DIR}/packaging/linux/icons/app-medium.svg"
    "${PROJECT_SOURCE_DIR}/packaging/linux/icons/app-small.svg")
set(ZEN_DESKTOP_ALIASES app.desktop app.mime.xml app.thumbnailer app.svg app-medium.svg app-small.svg)
foreach(file alias IN ZIP_LISTS ZEN_DESKTOP_FILES ZEN_DESKTOP_ALIASES)
    set_source_files_properties("${file}" PROPERTIES QT_RESOURCE_ALIAS "${alias}")
endforeach()
qt_add_resources(zen_ui "desktop" PREFIX "/desktop" FILES ${ZEN_DESKTOP_FILES})
