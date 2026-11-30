# SPDX-License-Identifier: GPL-2.0-or-later
# mume3d-libs (ADR 0188 in mume3d): mumetext (MUME's text), mumesync (the position sync), mumecore
# (MMapper's core) and mumeproto (the frontend protocol, FEAT.423 step 5; so far the game observer,
# the clock, GmcpMessage, the trade runner, the replay, subscriptions, the host interface, every
# message builder, the publishers, the prioritised Log and LoginMemory).
#
# Standalone:      cmake -S . -B build -G Ninja && cmake --build build && ctest --test-dir build
# From MMapper:    set MUMEPROTO_HOST_DIR and MUMEPROTO_HOST_LIBS (mumeproto/CMakeLists.txt),
#                  add_subdirectory(external/mume3d-libs) and link mumetext and mumeproto.
cmake_minimum_required(VERSION 3.21)
project(mume3d_libs LANGUAGES CXX)

if(PROJECT_IS_TOP_LEVEL)
    set(CMAKE_CXX_STANDARD 20)
    set(CMAKE_CXX_STANDARD_REQUIRED ON)
    set(CMAKE_CXX_EXTENSIONS OFF)
endif()

option(MUME3D_LIBS_TESTS "Build mume3d-libs' tests" ${PROJECT_IS_TOP_LEVEL})

find_package(Qt6 REQUIRED COMPONENTS Core)
if(MUME3D_LIBS_TESTS)
    find_package(Qt6 REQUIRED COMPONENTS Test)
    enable_testing()
endif()

add_subdirectory(mumesync)
add_subdirectory(mumetext)

# mumecore: MMapper's core (mumecore/CORE-BACKEND.md), on mumetext and mumesync. Its own options
# (WITH_STANDALONE for the mmapper-core program, WITH_ZLIB, ...) are MMapper's; its tests follow ours.
option(MUME3D_LIBS_CORE "Build mumecore, MMapper's core" ON)
if(MUME3D_LIBS_CORE)
    set(WITH_TESTS ${MUME3D_LIBS_TESTS} CACHE BOOL "Compile mumecore's unit tests")
    add_subdirectory(mumecore)
endif()

# mumeproto is built on its host's MMapper foundation (mumeproto/CMakeLists.txt): mumecore adds it
# on its own when it is built; otherwise the including project (the GUI MMapper) names its own.
if(NOT MUME3D_LIBS_CORE AND MUMEPROTO_HOST_DIR)
    add_subdirectory(mumeproto)
endif()
