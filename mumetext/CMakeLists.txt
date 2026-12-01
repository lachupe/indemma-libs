# SPDX-License-Identifier: GPL-2.0-or-later
# mumetext: MUME's lines and markup read into values (combat, trade, the character, items, the
# room's contents, doors, exits, weather, the account, login), with no I/O of its own: the host
# feeds it lines and commands and takes the values. Qt Core only.

file(GLOB MUMETEXT_SOURCES CONFIGURE_DEPENDS
    ${CMAKE_CURRENT_SOURCE_DIR}/src/mumetext/*.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/mumetext/*.h
    ${CMAKE_CURRENT_SOURCE_DIR}/src/mumetext/*.inc
    ${CMAKE_CURRENT_SOURCE_DIR}/src/mumetext/support/*.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/mumetext/support/*.h)

add_library(mumetext STATIC ${MUMETEXT_SOURCES})
add_library(indemma::mumetext ALIAS mumetext)
target_compile_features(mumetext PUBLIC cxx_std_20)
set_target_properties(mumetext PROPERTIES CXX_EXTENSIONS OFF POSITION_INDEPENDENT_CODE ON)
# Consumers write #include "mumetext/CombatLines.h"; the library's own files include each
# other by name.
target_include_directories(mumetext
    PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src
    PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src/mumetext)
target_link_libraries(mumetext PUBLIC Qt6::Core)
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(mumetext PRIVATE -Wall -Wextra -Wpedantic)
endif()

if(INDEMMA_LIBS_TESTS)
    add_subdirectory(tests)
endif()
