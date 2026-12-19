# SPDX-License-Identifier: GPL-3.0-or-later
# Compares images against reference images (golden images).
add_executable(zen-golden main.cpp)
target_link_libraries(zen-golden PRIVATE zen_io zen_core)
zen_configure_target(zen-golden)
