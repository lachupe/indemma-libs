# SPDX-License-Identifier: GPL-2.0-or-later
# mumeproto: the frontend protocol (FEAT.423 step 5, docs/mumeproto-design.md). So far (5a) what both
# MMapper builds publish into and the protocol listens to: the game observer, the MUME clock and
# mumemoment, GmcpMessage, RoomPosition, SendToUserSourceEnum and MsspTime; the clock's tick runs
# on the host's timer (HostTimer).
#
# mumeproto is built on its host's MMapper foundation (global/, map/: Signal2, TaggedString,
# JsonDoc, the room enums, ServerRoomId, ...), which both builds have; a copy here would define the
# same names twice in one program. The host says where it is before adding this directory:
#   MUMEPROTO_HOST_DIR   the directory holding global/ and map/ (MMapper's src/, mumecore/src/)
#   MUMEPROTO_HOST_LIBS  the targets that build them (mm_global, mm_map)
# The host adds it from its own directory scope, so that it is compiled with the host's
# definitions (_GLIBCXX_DEBUG in Debug, ...).
if(NOT MUMEPROTO_HOST_DIR OR NOT MUMEPROTO_HOST_LIBS)
    message(FATAL_ERROR "mumeproto: set MUMEPROTO_HOST_DIR and MUMEPROTO_HOST_LIBS (see mumeproto/CMakeLists.txt)")
endif()

file(GLOB MUMEPROTO_SOURCES CONFIGURE_DEPENDS
    ${CMAKE_CURRENT_LIST_DIR}/src/mumeproto/*.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/mumeproto/*.h)

add_library(mumeproto STATIC ${MUMEPROTO_SOURCES})
add_library(mume3d::mumeproto ALIAS mumeproto)
target_compile_features(mumeproto PUBLIC cxx_std_20)
set_target_properties(mumeproto PROPERTIES
    AUTOMOC ON
    CXX_EXTENSIONS OFF
    POSITION_INDEPENDENT_CODE ON)
# Consumers and the library itself write #include "mumeproto/gameobserver.h"; the library's files
# include the host's foundation as "global/Signal2.h", "map/roomid.h".
target_include_directories(mumeproto PUBLIC ${CMAKE_CURRENT_LIST_DIR}/src ${MUMEPROTO_HOST_DIR})
target_link_libraries(mumeproto PUBLIC Qt6::Core mumetext ${MUMEPROTO_HOST_LIBS})

if(MUME3D_LIBS_TESTS)
    add_executable(TestClock ${CMAKE_CURRENT_LIST_DIR}/tests/TestClock.cpp
                                      ${CMAKE_CURRENT_LIST_DIR}/tests/TestClock.h)
    set_target_properties(TestClock PROPERTIES AUTOMOC ON CXX_EXTENSIONS OFF)
    target_link_libraries(TestClock PRIVATE mumeproto Qt6::Test)
    add_test(NAME TestClock COMMAND TestClock)
endif()
