# SPDX-License-Identifier: GPL-3.0-or-later
# Image core without a Qt dependency.
add_library(zen_core STATIC
    zen/core/ColorBgra.h
    zen/core/Clipboard.cpp zen/core/Clipboard.h
    zen/core/Compositor.cpp zen/core/Compositor.h
    zen/core/Document.cpp zen/core/Document.h
    zen/core/Geometry.h
    zen/core/History.cpp zen/core/History.h
    zen/core/ImageOperations.cpp zen/core/ImageOperations.h
    zen/core/Layer.h
    zen/core/Metadata.cpp zen/core/Metadata.h
    zen/core/LayerOperations.cpp zen/core/LayerOperations.h
    zen/core/Property.cpp zen/core/Property.h
    zen/core/Quantize.cpp zen/core/Quantize.h
    zen/core/Raster.cpp zen/core/Raster.h
    zen/core/Gradient.cpp zen/core/Gradient.h
    zen/core/Hatch.cpp zen/core/Hatch.h
    zen/core/RotateZoom.cpp zen/core/RotateZoom.h
    zen/core/Shapes.cpp zen/core/Shapes.h
    zen/core/Stroke.cpp zen/core/Stroke.h
    zen/core/Resample.cpp zen/core/Resample.h
    zen/core/Selection.cpp zen/core/Selection.h
    zen/core/SelectionOperations.cpp zen/core/SelectionOperations.h
    zen/core/TileDiffHistoryItem.cpp zen/core/TileDiffHistoryItem.h
    zen/core/TiledSurface.cpp zen/core/TiledSurface.h
    zen/core/Transform.cpp zen/core/Transform.h
    zen/core/Translate.cpp zen/core/Translate.h
)
target_include_directories(zen_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
find_package(Threads REQUIRED)
target_link_libraries(zen_core PRIVATE Threads::Threads)
zen_configure_target(zen_core)
