# SPDX-License-Identifier: GPL-3.0-or-later
# Common compiler settings for all Zenolith targets.

function(zen_configure_target target)
    target_compile_features(${target} PUBLIC cxx_std_20)
    if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
        target_compile_options(${target} PRIVATE
            -Wall -Wextra -Wpedantic -Wshadow -Wnon-virtual-dtor -Woverloaded-virtual
            -Wimplicit-fallthrough)
        if(ZEN_WARNINGS_AS_ERRORS)
            target_compile_options(${target} PRIVATE -Werror)
        endif()
    endif()
    if(ZEN_SANITIZE)
        string(REPLACE ";" "," _sanitizers "${ZEN_SANITIZE}")
        target_compile_options(${target} PRIVATE -fsanitize=${_sanitizers} -fno-omit-frame-pointer)
        target_link_options(${target} PRIVATE -fsanitize=${_sanitizers})
    endif()
endfunction()
