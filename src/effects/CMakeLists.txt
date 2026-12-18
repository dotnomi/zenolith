# SPDX-License-Identifier: GPL-3.0-or-later
# Adjustments and effects without a Qt dependency: property schema,
# effect interface, registry and a multithreaded, cancelable runner.
find_package(Threads REQUIRED)
add_library(zen_effects STATIC
    zen/effects/Adjustments.cpp
    zen/effects/ArtisticEffects.cpp
    zen/effects/BlurEffects.cpp
    zen/effects/DistortEffects.cpp
    zen/effects/Effect.cpp zen/effects/Effect.h
    zen/effects/EffectKit.cpp zen/effects/EffectKit.h
    zen/effects/PhotoEffects.cpp
    zen/effects/PixelMath.cpp zen/effects/PixelMath.h
    zen/effects/Property.cpp zen/effects/Property.h
    zen/effects/RenderEffects.cpp
)
target_include_directories(zen_effects PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(zen_effects PUBLIC zen_core PRIVATE Threads::Threads)
zen_configure_target(zen_effects)
