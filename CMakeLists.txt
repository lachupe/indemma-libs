# SPDX-License-Identifier: GPL-2.0-or-later
# indemma-libs (ADR 0188 in Indemma): mumetext (MUME's text), mumesync (the position sync), mumecore
# (MMapper's core) and mumeproto (the frontend protocol, FEAT.423 step 5; so far the game observer,
# the clock, GmcpMessage, the trade runner, the replay, subscriptions, the host interface, every
# message builder, the publishers, the prioritised Log and LoginMemory).
#
# Standalone:      cmake -S . -B build -G Ninja && cmake --build build && ctest --test-dir build
# From MMapper:    set MUMEPROTO_HOST_DIR and MUMEPROTO_HOST_LIBS (mumeproto/CMakeLists.txt),
#                  add_subdirectory(external/indemma-libs) and link mumetext and mumeproto.
cmake_minimum_required(VERSION 3.21)
project(indemma_libs LANGUAGES CXX)

if(PROJECT_IS_TOP_LEVEL)
    set(CMAKE_CXX_STANDARD 20)
    set(CMAKE_CXX_STANDARD_REQUIRED ON)
    set(CMAKE_CXX_EXTENSIONS OFF)
endif()

option(INDEMMA_LIBS_TESTS "Build indemma-libs' tests" ${PROJECT_IS_TOP_LEVEL})

# One C++ standard library for every library here: mumecore (MMapper's CMake) turns on the libstdc++ debug containers
# in Debug (-D_GLIBCXX_DEBUG), which changes the std:: types' symbols (std::__debug::vector). A library compiled
# without it (mumetext, mumesync) then does not link with mumecore (FIX.770 in Indemma). Standalone, set it here for
# all of them; from MMapper, MMapper's own add_definitions() above add_subdirectory() already does the same.
string(TOUPPER "${CMAKE_BUILD_TYPE}" INDEMMA_LIBS_BUILD_TYPE)  # as mumecore decides it (MMAPPER_IS_DEBUG)
if(PROJECT_IS_TOP_LEVEL AND NOT MSVC AND INDEMMA_LIBS_BUILD_TYPE STREQUAL "DEBUG")
    add_compile_definitions(_GLIBCXX_DEBUG)
endif()

find_package(Qt6 REQUIRED COMPONENTS Core)
if(INDEMMA_LIBS_TESTS)
    find_package(Qt6 REQUIRED COMPONENTS Test)
    enable_testing()
endif()

add_subdirectory(mumesync)
add_subdirectory(mumetext)

# mumecore: MMapper's core (mumecore/CORE-BACKEND.md), on mumetext and mumesync. Its own options
# (WITH_STANDALONE for the mmapper-core program, WITH_ZLIB, ...) are MMapper's; its tests follow ours.
option(INDEMMA_LIBS_CORE "Build mumecore, MMapper's core" ON)
if(INDEMMA_LIBS_CORE)
    set(WITH_TESTS ${INDEMMA_LIBS_TESTS} CACHE BOOL "Compile mumecore's unit tests")
    add_subdirectory(mumecore)
endif()

# mumeproto is built on its host's MMapper foundation (mumeproto/CMakeLists.txt): mumecore adds it
# on its own when it is built; otherwise the including project (the GUI MMapper) names its own.
if(NOT INDEMMA_LIBS_CORE AND MUMEPROTO_HOST_DIR)
    add_subdirectory(mumeproto)
endif()
