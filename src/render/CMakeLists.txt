# SPDX-License-Identifier: GPL-3.0-or-later
# Canvas. Interim QPainter with a tile cache; a QRhi renderer will follow.
add_library(zen_render STATIC
    zen/render/CanvasView.cpp zen/render/CanvasView.h
    zen/render/TileCache.cpp zen/render/TileCache.h
)
target_include_directories(zen_render PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(zen_render PUBLIC zen_core zen_tools Qt6::Widgets)
zen_configure_target(zen_render)
