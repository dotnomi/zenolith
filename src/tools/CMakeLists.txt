# SPDX-License-Identifier: GPL-3.0-or-later
# Tools without a Qt dependency; the canvas provides the ToolContext.
add_library(zen_tools STATIC
    zen/tools/GradientTool.cpp
    zen/tools/LineCurveTool.cpp
    zen/tools/NavigationTools.cpp
    zen/tools/PaintTools.cpp
    zen/tools/SelectionTools.cpp
    zen/tools/ShapesTool.cpp
    zen/tools/TextTool.cpp
    zen/tools/Tool.h
    zen/tools/ToolRegistry.cpp zen/tools/ToolRegistry.h
    zen/tools/ZoomLevels.cpp zen/tools/ZoomLevels.h
)
target_include_directories(zen_tools PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(zen_tools PUBLIC zen_core)
zen_configure_target(zen_tools)
