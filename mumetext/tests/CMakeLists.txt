# SPDX-License-Identifier: GPL-2.0-or-later
# mumetext's tests, moved from MMapper's tests/ with the readers: each is a QtTest program.

set(CMAKE_AUTOMOC ON)

function(mumetext_test name)
    add_executable(${name} ${name}.cpp ${name}.h ${ARGN})
    target_link_libraries(${name} PRIVATE mumetext Qt6::Core Qt6::Test)
    target_include_directories(${name} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    set_target_properties(${name} PROPERTIES CXX_EXTENSIONS OFF)
    add_test(NAME ${name} COMMAND ${name})
endfunction()

mumetext_test(TestAccountLines)
mumetext_test(TestCharLines)
mumetext_test(TestCombatLines)
mumetext_test(TestExitLooks)
mumetext_test(TestFollowers)
mumetext_test(TestItemLines)
mumetext_test(TestLineReaders TradeReaders.h)
mumetext_test(TestLoginLines)
mumetext_test(TestLogLines LogLinesData.h)
mumetext_test(TestQuestionLines)
mumetext_test(TestRefusedDoors)
mumetext_test(TestRoomContents)
mumetext_test(TestRoomEvents)
mumetext_test(TestTrackLines)
mumetext_test(TestTradeLines TradeReaders.h)
mumetext_test(TestWeatherLines)
mumetext_test(TestWhoisLines)
mumetext_test(TestXmlElements)

add_test(NAME PatternOnly
    COMMAND ${CMAKE_COMMAND} -DROOT=${CMAKE_CURRENT_SOURCE_DIR}/../.. -P ${CMAKE_CURRENT_SOURCE_DIR}/PatternOnly.cmake)
