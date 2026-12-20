# SPDX-License-Identifier: GPL-3.0-or-later
# Modules as separate libraries. Dependencies only point downward:
# app → ui → render/tools/io/effects/plugins → core
add_subdirectory(core)
add_subdirectory(io)
add_subdirectory(effects)
add_subdirectory(tools)
add_subdirectory(plugins)
add_subdirectory(render)
add_subdirectory(ui)
add_subdirectory(app)
