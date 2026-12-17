# SPDX-License-Identifier: GPL-3.0-or-later
qt_add_executable(zen_app main.cpp)
set_target_properties(zen_app PROPERTIES OUTPUT_NAME "${ZEN_EXECUTABLE_NAME}")
target_link_libraries(zen_app PRIVATE zen_ui)
zen_configure_target(zen_app)
install(TARGETS zen_app RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
