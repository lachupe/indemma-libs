add_compile_definitions(MM_TESTING)

include_directories(
    ${CMAKE_CURRENT_SOURCE_DIR}/../src
)

include_directories(SYSTEM ${GLM_INCLUDE_DIR})
include_directories(SYSTEM ${IMMER_INCLUDE_DIR})

if(MMAPPER_IS_DEBUG)
    if(CMAKE_CXX_COMPILER_ID MATCHES "Clang")
        add_compile_options(
            -Wno-extra-semi-stmt
            -Wno-missing-noreturn
            -Wno-unreachable-code-return
            -Wno-unused-const-variable
            -Wno-unused-function
            -Wno-unused-parameter
            -Wno-unused-template
            -Wno-unused-variable
            -Werror=unused-result
        )
    endif()
endif()

# Common test library
add_library(mm_test STATIC
    ../src/configuration/configuration.cpp
    ../src/configuration/configuration.h
    ../src/observer/gameobserver.cpp
    ../src/observer/gameobserver.h
    ../src/parser/ObserverAdapters.cpp
    ../src/parser/ObserverAdapters.h
    ../src/proxy/GmcpMessage.cpp
    ../src/proxy/GmcpMessage.h
)
set_target_properties(mm_test PROPERTIES
    CXX_STANDARD 20
    CXX_STANDARD_REQUIRED ON
    CXX_EXTENSIONS OFF
    COMPILE_FLAGS "${WARNING_FLAGS}"
)
target_link_libraries(mm_test
    mm_global
    mumetext
    Qt6::Core
    coverage_config
)

# The parser's line readers are mumetext's (mume3d-libs); their own tests are there.
add_library(mm_parser_lines INTERFACE)
target_link_libraries(mm_parser_lines INTERFACE mumetext)

# Clock
set(clock_SRCS
    ../src/clock/mumeclock.cpp
    ../src/clock/mumeclock.h
    ../src/clock/mumemoment.cpp
    ../src/clock/mumemoment.h
    )
set(TestClock_SRCS testclock.cpp)
add_executable(TestClock ${TestClock_SRCS} ${clock_SRCS})
add_dependencies(TestClock mm_test mm_global)
target_link_libraries(TestClock
        mm_test
        mm_global
        Qt6::Test
        coverage_config)
set_target_properties(
  TestClock PROPERTIES
  CXX_STANDARD 20
  CXX_STANDARD_REQUIRED ON
  CXX_EXTENSIONS OFF
  COMPILE_FLAGS "${WARNING_FLAGS}"
)
add_test(NAME TestClock COMMAND TestClock)

# Parser
set(TestParser_SRCS testparser.cpp)
add_executable(TestParser ${TestParser_SRCS})
add_dependencies(TestParser mm_test mm_global mm_map)
target_link_libraries(TestParser
        mm_map
        mm_test
        mm_global
        Qt6::Test
        coverage_config)
set_target_properties(
  TestParser PROPERTIES
  CXX_STANDARD 20
  CXX_STANDARD_REQUIRED ON
  CXX_EXTENSIONS OFF
  COMPILE_FLAGS "${WARNING_FLAGS}"
)
add_test(NAME TestParser COMMAND TestParser)

# Proxy
set(proxy_SRCS
    ../src/proxy/GmcpModule.cpp
    ../src/proxy/GmcpModule.h
    ../src/proxy/GmcpUtils.cpp
    ../src/proxy/GmcpUtils.h
    ../src/proxy/telnetfilter.cpp
    ../src/proxy/telnetfilter.h
     )
set(TestProxy_SRCS TestProxy.cpp)
add_executable(TestProxy ${TestProxy_SRCS} ${proxy_SRCS})
add_dependencies(TestProxy mm_test mm_global)
target_link_libraries(TestProxy mm_test mm_global Qt6::Test coverage_config)
set_target_properties(
  TestProxy PROPERTIES
  CXX_STANDARD 20
  CXX_STANDARD_REQUIRED ON
  CXX_EXTENSIONS OFF
  COMPILE_FLAGS "${WARNING_FLAGS}"
)
add_test(NAME TestProxy COMMAND TestProxy)

# Frontend protocol (the core's output, with or without the standalone program's WebSocket)
if(TRUE)
    set(frontend_SRCS
        ../src/frontend/FrontendSync.cpp
        ../src/frontend/FrontendSync.h
        ../src/frontend/FrontendLoginMemory.cpp
        ../src/frontend/FrontendLoginMemory.h
        ../src/frontend/FrontendMessagesAccount.cpp
        ../src/frontend/FrontendMessagesChar.cpp
        ../src/frontend/FrontendMessagesRoom.cpp
        ../src/frontend/FrontendMessagesSession.cpp
        ../src/frontend/FrontendMessagesTime.cpp
        ../src/frontend/FrontendMessagesXml.cpp
        ../src/frontend/FrontendMessages.h
        ../src/frontend/FrontendReplayCache.cpp
        ../src/frontend/FrontendReplayCache.h
        ../src/frontend/FrontendReplayPolicy.cpp
        ../src/frontend/FrontendReplayPolicy.h
        ../src/frontend/FrontendReplayState.cpp
        ../src/frontend/FrontendReplayState.h
        ../src/frontend/ImportantLog.cpp
        ../src/frontend/ImportantLog.h
        ../src/frontend/LogRules.cpp
        ../src/frontend/LogRules.h
        ../src/frontend/FrontendSubscriptions.cpp
        ../src/frontend/FrontendSubscriptions.h
        ../src/proxy/GmcpModule.cpp
        ../src/proxy/GmcpModule.h
        ../src/proxy/GmcpUtils.cpp
        ../src/proxy/GmcpUtils.h
        )
    set(TestFrontend_SRCS TestFrontend.cpp)
    # The clock is there for MMapper.Time.State, which FrontendMessages builds from a MumeMoment.
    add_executable(TestFrontend ${TestFrontend_SRCS} ${frontend_SRCS} ${clock_SRCS})
    add_dependencies(TestFrontend mm_test mm_global mm_map)
    target_link_libraries(TestFrontend
            mm_parser_lines
            mm_map
            mm_test
            mm_global
                Qt6::Test
            coverage_config)
    set_target_properties(
      TestFrontend PROPERTIES
      CXX_STANDARD 20
      CXX_STANDARD_REQUIRED ON
      CXX_EXTENSIONS OFF
      COMPILE_FLAGS "${WARNING_FLAGS}"
    )
    # The frames TestFrontend::goldenFramesTest compares with what the builders make now.
    target_compile_definitions(TestFrontend PRIVATE
        MM_FRONTEND_GOLDEN_DIR="${CMAKE_CURRENT_SOURCE_DIR}/golden/frontend")
    add_test(NAME TestFrontend COMMAND TestFrontend)

    # The vocabulary file mume3d copies must match the sources it is read from.
    find_package(Python3 QUIET COMPONENTS Interpreter)
    if(Python3_Interpreter_FOUND)
        add_test(NAME ProtocolVocab
                 COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/../tools/protocol_vocab.py --check)
    endif()

    # The prioritised Log: its rules, its situation, and the tags the parser's readers give
    set(TestLogRules_SRCS
        TestLogRules.cpp
        TestLogRules.h
        )
    add_executable(TestLogRules ${TestLogRules_SRCS} ${frontend_SRCS} ${clock_SRCS})
    add_dependencies(TestLogRules mm_test mm_global mm_map)
    target_link_libraries(TestLogRules
            mm_parser_lines
            mm_map
            mm_test
            mm_global
                Qt6::Test
            coverage_config)
    set_target_properties(
      TestLogRules PROPERTIES
      CXX_STANDARD 20
      CXX_STANDARD_REQUIRED ON
      CXX_EXTENSIONS OFF
      COMPILE_FLAGS "${WARNING_FLAGS}"
    )
    target_compile_definitions(TestLogRules PRIVATE
        MMAPPER_LOG_RULES_JSON="${PROJECT_SOURCE_DIR}/src/resources/log/rules.json")
    add_test(NAME TestLogRules COMMAND TestLogRules)

    # Trade operations: the steps, the pager answers and the viewer, against a scripted MUME;
    # and the quiet command, with the parser's readers beside the runner
    set(TestCommandRunner_SRCS
        TestCommandRunner.cpp
        ../src/frontend/FrontendSubscriptions.cpp
        ../src/frontend/FrontendSubscriptions.h
        ../src/frontend/CommandRunner.cpp
        ../src/frontend/CommandRunner.h
        ../src/frontend/TradeMessages.cpp
        ../src/frontend/TradeMessages.h
        ../src/frontend/ViewerClaim.cpp
        ../src/frontend/ViewerClaim.h
        ../src/proxy/GmcpModule.cpp
        ../src/proxy/GmcpModule.h
        ../src/proxy/GmcpUtils.cpp
        ../src/proxy/GmcpUtils.h
        )
    add_executable(TestCommandRunner ${TestCommandRunner_SRCS})
    add_dependencies(TestCommandRunner mm_test mm_global)
    target_link_libraries(TestCommandRunner
            mm_parser_lines
            mm_test
            mm_global
            Qt6::Test
            coverage_config)
    set_target_properties(
      TestCommandRunner PROPERTIES
      CXX_STANDARD 20
      CXX_STANDARD_REQUIRED ON
      CXX_EXTENSIONS OFF
      COMPILE_FLAGS "${WARNING_FLAGS}"
    )
    add_test(NAME TestCommandRunner COMMAND TestCommandRunner)

    # The trade packages' JSON, from what mumetext's trade readers give
    set(TestTradeMessages_SRCS
        TestTradeMessages.cpp
        TestTradeMessages.h
        ../src/frontend/TradeMessages.cpp
        ../src/frontend/TradeMessages.h
        )
    add_executable(TestTradeMessages ${TestTradeMessages_SRCS})
    add_dependencies(TestTradeMessages mm_test mm_global)
    target_link_libraries(TestTradeMessages
            mm_parser_lines
            mm_test
            mm_global
            Qt6::Test
            coverage_config)
    set_target_properties(
      TestTradeMessages PROPERTIES
      CXX_STANDARD 20
      CXX_STANDARD_REQUIRED ON
      CXX_EXTENSIONS OFF
      COMPILE_FLAGS "${WARNING_FLAGS}"
    )
    add_test(NAME TestTradeMessages COMMAND TestTradeMessages)
endif()

# Global
set(TestGlobal_SRCS TestGlobal.cpp)
add_executable(TestGlobal ${TestGlobal_SRCS})
add_dependencies(TestGlobal mm_global)
target_link_libraries(TestGlobal
        mm_global
        Qt6::Test
        coverage_config)
set_target_properties(
  TestGlobal PROPERTIES
  CXX_STANDARD 20
  CXX_STANDARD_REQUIRED ON
  CXX_EXTENSIONS OFF
  COMPILE_FLAGS "${WARNING_FLAGS}"
)
add_test(NAME TestGlobal COMMAND TestGlobal)

# No absolute /home/<user> paths in committed sources and tests (ARCH.19).
add_test(NAME NoAbsoluteHomePaths
    COMMAND ${CMAKE_COMMAND} -DSOURCE_DIR=${CMAKE_CURRENT_SOURCE_DIR}/.. -P ${CMAKE_CURRENT_SOURCE_DIR}/check_no_home_paths.cmake)

# The core library on its own: a plain main(), no QCoreApplication, no event loop. It feeds a
# recorded MUME stream (telnet, GMCP, XML; once MCCP-compressed) and checks what comes out.
add_executable(TestMumeCore TestMumeCore.cpp)
target_link_libraries(TestMumeCore mumecore)
if(WITH_ZLIB)
    target_include_directories(TestMumeCore SYSTEM PRIVATE ${ZLIB_INCLUDE_DIRS})
    target_link_libraries(TestMumeCore ${ZLIB_LIBRARIES})
endif()
set_target_properties(
  TestMumeCore PROPERTIES
  CXX_STANDARD 20
  CXX_STANDARD_REQUIRED ON
  CXX_EXTENSIONS OFF
  COMPILE_FLAGS "${WARNING_FLAGS}"
)
add_test(NAME TestMumeCore COMMAND TestMumeCore)

