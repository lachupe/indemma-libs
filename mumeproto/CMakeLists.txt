# SPDX-License-Identifier: GPL-2.0-or-later
# mumeproto: the frontend protocol (FEAT.423 step 5, docs/mumeproto-design.md). So far:
# - (5a) what both MMapper builds publish into and the protocol listens to: the game observer, the
#   MUME clock and mumemoment, GmcpMessage, RoomPosition, SendToUserSourceEnum and MsspTime;
# - (5b) what both builds had as the same files: CommandRunner (the trade operations), the replay
#   (FrontendReplayCache, -Policy, -State), FrontendSubscriptions with GmcpModule, ViewerClaim,
#   TradeMessages, the Account, Char and Xml builders (FrontendMessages.h) and the JSON helpers
#   they share (FrontendJson.h);
# - (5c) the host interface (Host.h: the room the player stands in, the loaded map), the Room,
#   Session and Time builders, the single MMapper.Map.Position, and FrontendPublishers, the table
#   from the observer's signals to the packages;
# - (5d) the prioritised Log (LogRules, ImportantLog and the shipped rules, resources/log/rules.json)
#   and LoginMemory, on the host's storage (Host.h: the account, the user's rules);
# Two timers run on the host's timer (HostTimer): the clock's tick and the trade pacing.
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

# The shipped Log rules, :/log/rules.json (ImportantLog::loadDefaults() initialises them).
qt_add_resources(MUMEPROTO_QRC ${CMAKE_CURRENT_LIST_DIR}/resources/mumeproto.qrc)

add_library(mumeproto STATIC ${MUMEPROTO_SOURCES} ${MUMEPROTO_QRC})
add_library(indemma::mumeproto ALIAS mumeproto)
target_compile_features(mumeproto PUBLIC cxx_std_20)
set_target_properties(mumeproto PROPERTIES
    AUTOMOC ON
    CXX_EXTENSIONS OFF
    POSITION_INDEPENDENT_CODE ON)
# Consumers and the library itself write #include "mumeproto/gameobserver.h"; the library's files
# include the host's foundation as "global/Signal2.h", "map/roomid.h".
target_include_directories(mumeproto PUBLIC ${CMAKE_CURRENT_LIST_DIR}/src ${MUMEPROTO_HOST_DIR})
target_link_libraries(mumeproto PUBLIC Qt6::Core mumetext ${MUMEPROTO_HOST_LIBS})

if(INDEMMA_LIBS_TESTS)
    function(mumeproto_test name)
        add_executable(${name} ${ARGN})
        set_target_properties(${name} PROPERTIES AUTOMOC ON CXX_EXTENSIONS OFF)
        target_link_libraries(${name} PRIVATE mumeproto Qt6::Test)
        add_test(NAME ${name} COMMAND ${name})
    endfunction()
    set(T ${CMAKE_CURRENT_LIST_DIR}/tests)
    mumeproto_test(TestClock ${T}/TestClock.cpp ${T}/TestClock.h)
    mumeproto_test(TestCommandList ${T}/TestCommandList.cpp ${T}/TestCommandList.h)
    mumeproto_test(TestTradeMessages ${T}/TestTradeMessages.cpp ${T}/TestTradeMessages.h)
    # The golden frames of every builder, with a GUI-host and a core-host case where the host fills
    # a package differently (MM_UPDATE_GOLDEN=1 rewrites them).
    mumeproto_test(TestFrontendFrames ${T}/TestFrontendFrames.cpp ${T}/TestFrontendFrames.h)
    target_compile_definitions(TestFrontendFrames PRIVATE
        MM_FRONTEND_GOLDEN_DIR="${T}/golden/frontend")
    # The trade operations against a scripted MUME. The parser's glue between mumetext's readers
    # and the observer (parser/ObserverAdapters, the same file in both builds) is the host's.
    mumeproto_test(TestCommandRunner ${T}/TestCommandRunner.cpp ${T}/TestCommandRunner.h
                   ${T}/TradeReaders.h
                   ${MUMEPROTO_HOST_DIR}/parser/ObserverAdapters.cpp
                   ${MUMEPROTO_HOST_DIR}/parser/ObserverAdapters.h)
    # The prioritised Log: its rules, its situation, the user's rules on the host's storage, and
    # the tags the parser's readers give (the same glue as TestCommandRunner).
    mumeproto_test(TestLogRules ${T}/TestLogRules.cpp ${T}/TestLogRules.h ${T}/TestHost.h
                   ${MUMEPROTO_HOST_DIR}/parser/ObserverAdapters.cpp
                   ${MUMEPROTO_HOST_DIR}/parser/ObserverAdapters.h)
    target_compile_definitions(TestLogRules PRIVATE
        MMAPPER_LOG_RULES_JSON="${CMAKE_CURRENT_LIST_DIR}/resources/log/rules.json")
    mumeproto_test(TestWildcardPattern ${T}/TestWildcardPattern.cpp ${T}/TestWildcardPattern.h)
    # The line engine: one answer per line (level, mark, zone, sound, actions) from the shipped Log rules and the
    # player's layered rules (FEAT.456).
    mumeproto_test(TestLineEngine ${T}/TestLineEngine.cpp ${T}/TestLineEngine.h)
    target_compile_definitions(TestLineEngine PRIVATE
        MMAPPER_LOG_RULES_JSON="${CMAKE_CURRENT_LIST_DIR}/resources/log/rules.json")
    # MMapper.Session.RememberLogin: the login held until MUME accepts it, then the host's.
    mumeproto_test(TestLoginMemory ${T}/TestLoginMemory.cpp ${T}/TestLoginMemory.h ${T}/TestHost.h)
    # MMapper.Input.Ping: GMCP Core.Ping to MUME, its answer to the frontends (Indemma FEAT.466).
    mumeproto_test(TestLinkPing ${T}/TestLinkPing.cpp ${T}/TestLinkPing.h)
endif()
