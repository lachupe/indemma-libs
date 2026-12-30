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
    ../src/parser/ObserverAdapters.cpp
    ../src/parser/ObserverAdapters.h
)
set_target_properties(mm_test PROPERTIES
    CXX_STANDARD 20
    CXX_STANDARD_REQUIRED ON
    CXX_EXTENSIONS OFF
    COMPILE_FLAGS "${WARNING_FLAGS}"
)
target_link_libraries(mm_test
    mumeproto
    mm_global
    mumetext
    Qt6::Core
    coverage_config
)

# The parser's line readers are mumetext's (indemma-libs); their own tests are there.
add_library(mm_parser_lines INTERFACE)
target_link_libraries(mm_parser_lines INTERFACE mumetext)

# The clock (MumeClock, MumeMoment) is mumeproto's; its test (TestClock) is there.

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
    ../src/proxy/GmcpUtils.cpp
    ../src/proxy/GmcpUtils.h
    ../src/proxy/NewEnviron.cpp
    ../src/proxy/NewEnviron.h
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
        ../src/frontend/FrontendHostRoom.cpp
        ../src/frontend/FrontendHostRoom.h
        ../src/proxy/GmcpUtils.cpp
        ../src/proxy/GmcpUtils.h
        )
    set(TestFrontend_SRCS TestFrontend.cpp)
    add_executable(TestFrontend ${TestFrontend_SRCS} ${frontend_SRCS})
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
    # mumeproto's golden frames: TestFrontend::goldenFramesTest checks the core-host cases
    # against this build's host.
    target_compile_definitions(TestFrontend PRIVATE
        MM_FRONTEND_GOLDEN_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../../mumeproto/tests/golden/frontend")
    add_test(NAME TestFrontend COMMAND TestFrontend)

    # The vocabulary file Indemma copies must match the sources it is read from.
    find_package(Python3 QUIET COMPONENTS Interpreter)
    if(Python3_Interpreter_FOUND)
        add_test(NAME ProtocolVocab
                 COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/../tools/protocol_vocab.py --check)
    endif()

    # TestCommandRunner, TestTradeMessages, TestLogRules and TestLoginMemory are mumeproto's
    # (mumeproto/tests).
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

add_executable(TestSpeech TestSpeech.cpp CoreGame.h)
target_link_libraries(TestSpeech mumecore)
set_target_properties(
  TestSpeech PROPERTIES
  CXX_STANDARD 20
  CXX_STANDARD_REQUIRED ON
  CXX_EXTENSIONS OFF
  COMPILE_FLAGS "${WARNING_FLAGS}"
)
add_test(NAME TestSpeech COMMAND TestSpeech)

add_executable(TestCommandFlow TestCommandFlow.cpp)
target_link_libraries(TestCommandFlow mumecore)
set_target_properties(
  TestCommandFlow PROPERTIES
  CXX_STANDARD 20
  CXX_STANDARD_REQUIRED ON
  CXX_EXTENSIONS OFF
  COMPILE_FLAGS "${WARNING_FLAGS}"
)
add_test(NAME TestCommandFlow COMMAND TestCommandFlow)

# MMapper.Input.Quiet's "room": whose room display is hidden. The test drives the command list's
# clock (mumeproto/CommandClock.h), so the 5 s of quiet cost no real time.
add_executable(TestQuietRoom TestQuietRoom.cpp)
target_link_libraries(TestQuietRoom mumecore)
set_target_properties(
  TestQuietRoom PROPERTIES
  CXX_STANDARD 20
  CXX_STANDARD_REQUIRED ON
  CXX_EXTENSIONS OFF
  COMPILE_FLAGS "${WARNING_FLAGS}"
)
add_test(NAME TestQuietRoom COMMAND TestQuietRoom)

add_executable(TestPager TestPager.cpp CoreGame.h)
target_link_libraries(TestPager mumecore)
set_target_properties(
  TestPager PROPERTIES
  CXX_STANDARD 20
  CXX_STANDARD_REQUIRED ON
  CXX_EXTENSIONS OFF
  COMPILE_FLAGS "${WARNING_FLAGS}"
)
add_test(NAME TestPager COMMAND TestPager)

add_executable(TestQuestion TestQuestion.cpp CoreGame.h)
target_link_libraries(TestQuestion mumecore)
set_target_properties(
  TestQuestion PROPERTIES
  CXX_STANDARD 20
  CXX_STANDARD_REQUIRED ON
  CXX_EXTENSIONS OFF
  COMPILE_FLAGS "${WARNING_FLAGS}"
)
add_test(NAME TestQuestion COMMAND TestQuestion)


# What MUME (or anything posing as it) sends must never stop the core (Indemma FIX.823, ADR 0223):
# an unasked CHARSET TTABLE-IS, corrupt MCCP2 streams, odd subnegotiations, GMCP and lines, and
# seeded random telnet streams, each followed by a plain line the core must still read.
add_executable(TestNetRobust TestNetRobust.cpp)
target_link_libraries(TestNetRobust mumecore Qt6::Core)
if(WITH_ZLIB)
    target_include_directories(TestNetRobust SYSTEM PRIVATE ${ZLIB_INCLUDE_DIRS})
    target_link_libraries(TestNetRobust ${ZLIB_LIBRARIES})
endif()
set_target_properties(
  TestNetRobust PROPERTIES
  CXX_STANDARD 20
  CXX_STANDARD_REQUIRED ON
  CXX_EXTENSIONS OFF
  COMPILE_FLAGS "${WARNING_FLAGS}"
)
add_test(NAME TestNetRobust COMMAND TestNetRobust)

add_executable(FuzzCoreInput FuzzCoreInput.cpp)
target_link_libraries(FuzzCoreInput mumecore Qt6::Core)
if(WITH_ZLIB)
    target_include_directories(FuzzCoreInput SYSTEM PRIVATE ${ZLIB_INCLUDE_DIRS})
    target_link_libraries(FuzzCoreInput ${ZLIB_LIBRARIES})
endif()
set_target_properties(
  FuzzCoreInput PROPERTIES
  CXX_STANDARD 20
  CXX_STANDARD_REQUIRED ON
  CXX_EXTENSIONS OFF
  COMPILE_FLAGS "${WARNING_FLAGS}"
)
add_test(NAME FuzzCoreInput COMMAND FuzzCoreInput)
