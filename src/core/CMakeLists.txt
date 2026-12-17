# SPDX-License-Identifier: GPL-3.0-or-later
# Image core without a Qt dependency.
add_library(zen_core STATIC
    zen/core/ColorBgra.h
    zen/core/Compositor.cpp zen/core/Compositor.h
    zen/core/Document.cpp zen/core/Document.h
    zen/core/Geometry.h
    zen/core/History.cpp zen/core/History.h
    zen/core/Layer.h
    zen/core/LayerOperations.cpp zen/core/LayerOperations.h
    zen/core/TileDiffHistoryItem.cpp zen/core/TileDiffHistoryItem.h
    zen/core/TiledSurface.cpp zen/core/TiledSurface.h
)
target_include_directories(zen_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
zen_configure_target(zen_core)
