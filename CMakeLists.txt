# SPDX-License-Identifier: GPL-2.0-or-later
# mume3d-libs: what MUME's text means (mumetext) and, later, the frontend protocol (mumeproto),
# built once and used by MMapper's mume3d build and by its core library (mumecore).
#
# Standalone:      cmake -S . -B build -G Ninja && cmake --build build && ctest --test-dir build
# From MMapper:    add_subdirectory(external/mume3d-libs) and link mumetext.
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
