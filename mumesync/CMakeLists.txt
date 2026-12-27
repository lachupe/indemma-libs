# SPDX-License-Identifier: GPL-2.0-or-later
# mumesync (FEAT.414): keeping the player's position on the map without MUME's room id, from the room's
# name, description and exits. Plain C++17, no Qt; the host shows its map through mumesync::MapView.

add_library(mumesync STATIC
    src/mumesync/MapView.h
    src/mumesync/PackedMap.cpp
    src/mumesync/PackedMap.h
    src/mumesync/Sync.cpp
    src/mumesync/Sync.h
    src/mumesync/TextMatch.cpp
    src/mumesync/TextMatch.h)
add_library(indemma::mumesync ALIAS mumesync)
target_compile_features(mumesync PUBLIC cxx_std_17)
set_target_properties(mumesync PROPERTIES CXX_EXTENSIONS OFF POSITION_INDEPENDENT_CODE ON)
# Consumers write #include "mumesync/Sync.h".
target_include_directories(mumesync
    PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src
    PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src/mumesync)
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(mumesync PRIVATE -Wall -Wextra -Wpedantic)
endif()

if(INDEMMA_LIBS_TESTS)
    # Its own in-memory maps and generated walks.
    add_executable(TestMumeSync tests/TestMumeSync.cpp)
    target_link_libraries(TestMumeSync PRIVATE mumesync)
    add_test(NAME TestMumeSync COMMAND TestMumeSync)
endif()
