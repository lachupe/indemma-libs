# The core library (mumecore): Qt Core and zlib only, no I/O of its own. The standalone program's
# network (Qt Network, Qt WebSockets, OpenSSL) is in mmapper_standalone_SRCS below.
set(mmapper_SRCS
    core/HostMudSocket.cpp
    core/HostMudSocket.h
    core/MumeCore.cpp
    core/MumeCore.h
    clock/mumeclock.cpp
    clock/mumeclock.h
    clock/mumemoment.cpp
    clock/mumemoment.h
    configuration/configuration.cpp
    configuration/configuration.h
    global/AnsiOstream.cpp
    global/AnsiOstream.h
    global/AnsiTextUtils.cpp
    global/AnsiTextUtils.h
    global/Array.h
    global/Badge.cpp
    global/Badge.h
    global/CaseUtils.cpp
    global/CaseUtils.h
    global/CharUtils.cpp
    global/CharUtils.h
    global/Charset-Utf16.cpp
    global/Charset-Utf8.cpp
    global/Charset.cpp
    global/Charset.h
    global/Color.cpp
    global/Color.h
    global/ConfigConsts-Computed.h
    global/ConfigConsts.h
    global/ConfigEnums.h
    global/CoreTimer.cpp
    global/CoreTimer.h
    global/Consts.cpp
    global/Consts.h
    global/EnumIndexedArray.cpp
    global/EnumIndexedArray.h
    global/Flags.cpp
    global/Flags.h
    global/HideQDebug.cpp
    global/HideQDebug.h
    global/JsonArray.h
    global/JsonDoc.h
    global/JsonObj.cpp
    global/JsonObj.h
    global/JsonValue.cpp
    global/JsonValue.h
    global/LineUtils.cpp
    global/LineUtils.h
    global/MakeQPointer.h
    global/NullPointerException.cpp
    global/NullPointerException.h
    global/PrintUtils.cpp
    global/PrintUtils.h
    global/RAII.cpp
    global/RAII.h
    global/RuleOf5.h
    global/SendToUser.cpp
    global/SendToUser.h
    global/Signal2.h
    global/StringView.cpp
    global/StringView.h
    global/TaggedInt.h
    global/TaggedString.cpp
    global/TaggedString.h
    global/TextUtils.cpp
    global/TextUtils.h
    global/Version.h
    global/View.cpp
    global/View.h
    global/WeakHandle.cpp
    global/WeakHandle.h
    global/WinSock.cpp
    global/WinSock.h
    global/bits.h
    global/concepts.cpp
    global/concepts.h
    global/entities.cpp
    global/entities.h
    global/enums.h
    global/hash.h
    global/io.cpp
    global/io.h
    global/logging.cpp
    global/logging.h
    global/macros.h
    global/mm_source_location.h
    global/parserutils.cpp
    global/parserutils.h
    global/string_view_utils.cpp
    global/string_view_utils.h
    global/tests.cpp
    global/tests.h
    global/thread_utils.cpp
    global/thread_utils.h
    global/utils.cpp
    global/utils.h
    map/CommandId.cpp
    map/CommandId.h
    map/ExitDirection.cpp
    map/ExitDirection.h
    map/PromptFlags.cpp
    map/PromptFlags.h
    map/mmapper2room.cpp
    map/mmapper2room.h
    map/roomid.cpp
    map/roomid.h
    map/sanitizer.cpp
    map/sanitizer.h
    mpi/RemoteSessionId.h
    mpi/mpifilter.cpp
    mpi/mpifilter.h
    observer/gameobserver.cpp
    observer/gameobserver.h
    parser/Abbrev.cpp
    parser/Abbrev.h
    parser/AbstractParser-Actions.cpp
    parser/AbstractParser-Commands.cpp
    parser/Action.cpp
    parser/Action.h
    parser/CommandQueue.cpp
    parser/CommandQueue.h
    parser/LineFlags.h
    parser/ObserverAdapters.cpp
    parser/ObserverAdapters.h
    parser/RoomPosition.h
    parser/SendToUserSourceEnum.h
    parser/abstractparser.cpp
    parser/abstractparser.h
    parser/mumexmlparser-gmcp.cpp
    parser/mumexmlparser.cpp
    parser/mumexmlparser.h
    proxy/AbstractSocket.h
    proxy/AbstractTelnet.cpp
    proxy/AbstractTelnet.h
    proxy/GmcpMessage.cpp
    proxy/GmcpMessage.h
    proxy/GmcpModule.cpp
    proxy/GmcpModule.h
    proxy/GmcpUtils.cpp
    proxy/GmcpUtils.h
    proxy/MudSocket.cpp
    proxy/MudSocket.h
    proxy/MudTelnet.cpp
    proxy/MudTelnet.h
    proxy/PromptNewlines.h
    proxy/TaggedBytes.h
    proxy/TextCodec.cpp
    proxy/TextCodec.h
    proxy/UserTelnet.cpp
    proxy/UserTelnet.h
    proxy/VirtualSocket.cpp
    proxy/VirtualSocket.h
    proxy/connectionlistener.cpp
    proxy/connectionlistener.h
    proxy/proxy.cpp
    proxy/proxy.h
    proxy/telnetfilter.cpp
    proxy/telnetfilter.h
)

# The frontend protocol is the core's output: always in the library. WITH_FRONTEND is the
# standalone program's WebSocket for it.
list(APPEND mmapper_SRCS
        frontend/CommandRunner.cpp
        frontend/CommandRunner.h
        frontend/FrontendJson.h
        frontend/FrontendLoginMemory.cpp
        frontend/FrontendLoginMemory.h
        frontend/FrontendMessages.h
        frontend/FrontendMessagesAccount.cpp
        frontend/FrontendMessagesChar.cpp
        frontend/FrontendMessagesRoom.cpp
        frontend/FrontendMessagesSession.cpp
        frontend/FrontendMessagesTime.cpp
        frontend/FrontendMessagesXml.cpp
        frontend/FrontendPeer.h
        frontend/FrontendPublishers.cpp
        frontend/FrontendReplayCache.cpp
        frontend/FrontendReplayCache.h
        frontend/FrontendReplayPolicy.cpp
        frontend/FrontendReplayPolicy.h
        frontend/FrontendReplayState.cpp
        frontend/FrontendReplayState.h
        frontend/FrontendServer.cpp
        frontend/FrontendSync.cpp
        frontend/FrontendSync.h
        frontend/FrontendServer.h
        frontend/FrontendSession.cpp
        frontend/FrontendSession.h
        frontend/FrontendSubscriptions.cpp
        frontend/FrontendSubscriptions.h
        frontend/ImportantLog.cpp
        frontend/ImportantLog.h
        frontend/LogRules.cpp
        frontend/LogRules.h
        frontend/TradeMessages.cpp
        frontend/TradeMessages.h
        frontend/ViewerClaim.cpp
        frontend/ViewerClaim.h
)

# The standalone mmapper-core: the network around the library.
set(mmapper_standalone_SRCS
    main.cpp
    proxy/TcpSocket.cpp
    proxy/TcpSocket.h
    proxy/mumesocket.cpp
    proxy/mumesocket.h
    standalone/NetworkMudSocket.cpp
    standalone/NetworkMudSocket.h
    standalone/ProxyPortServer.cpp
    standalone/ProxyPortServer.h
)
if(WITH_FRONTEND)
    list(APPEND mmapper_standalone_SRCS
        standalone/FrontendWebSocketServer.cpp
        standalone/FrontendWebSocketServer.h
    )
endif()

qt_add_resources(mmapper_QRC resources/core.qrc)

configure_file(global/Version.cpp.in ${CMAKE_CURRENT_BINARY_DIR}/Version.cpp)
list(APPEND mmapper_SRCS "${CMAKE_CURRENT_BINARY_DIR}/Version.cpp")

if(MMAPPER_IS_DEBUG)
    if(NOT DEFINED CHECK_ODR)
        set(CHECK_ODR YES)
    endif()
endif()

if(CHECK_ODR)
    message(STATUS "Will check headers for ODR violations (slow)")
    # ODR Violation Check
    file(GLOB_RECURSE mmapper_HDRS RELATIVE ${CMAKE_CURRENT_SOURCE_DIR} *.h)
    list(SORT mmapper_HDRS)
    if(NOT WITH_FRONTEND)
        list(FILTER mmapper_HDRS EXCLUDE REGEX "^standalone/FrontendWebSocketServer")
    endif()
    file(WRITE ${CMAKE_CURRENT_BINARY_DIR}/odr.cpp "// This generated file exists to help detect ODR violations.\n"
        "// It will catch duplicate class names in header files,\n"
        "// but it will NOT catch duplicate names in source files.\n\n")
    foreach(header_path ${mmapper_HDRS})
        file(APPEND ${CMAKE_CURRENT_BINARY_DIR}/odr.cpp "#include \"${header_path}\"\n")
    endforeach()
    # In the program, which sees every header, network ones too.
    list(APPEND mmapper_standalone_SRCS "${CMAKE_CURRENT_BINARY_DIR}/odr.cpp")
endif()

# The value types and helpers the tests link against: global/ and the few map/ enums left.
set(mmapper_map_SRCS ${mmapper_SRCS})
set(mmapper_global_SRCS ${mmapper_SRCS})
list(FILTER mmapper_map_SRCS INCLUDE REGEX "^map/")
list(FILTER mmapper_global_SRCS INCLUDE REGEX "^global/")
list(FILTER mmapper_SRCS EXCLUDE REGEX "^map/")
list(FILTER mmapper_SRCS EXCLUDE REGEX "^global/")

add_library(mm_global STATIC ${mmapper_global_SRCS})
add_library(mm_map STATIC ${mmapper_map_SRCS})

# mumesync (FEAT.414) and mumetext (FEAT.423) are mume3d-libs' own libraries beside this one.
add_library(mumecore STATIC ${mmapper_SRCS} ${mmapper_QRC})
# `#include "core/MumeCore.h"` for whoever links it.
target_include_directories(mumecore PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})

set(mm_libs mm_map mm_global)

target_link_libraries(mumecore PUBLIC
    Qt6::Core
    # note: link order matters on some platforms. include ${mm_libs} twice if you have a link failure.
    ${mm_libs}
    mumesync
    ${CMAKE_THREAD_LIBS_INIT}
    coverage_config
)

if(WITH_STANDALONE)
    add_executable(mmapper-core ${mmapper_standalone_SRCS})
    target_link_libraries(mmapper-core PUBLIC mumecore Qt6::Core Qt6::Network ${mm_libs})
endif()

set(mm_targets mumecore mm_global mm_map)
if(WITH_STANDALONE)
    list(APPEND mm_targets mmapper-core)
endif()
foreach(target ${mm_targets})
    set_target_properties(
      ${target} PROPERTIES
      CXX_STANDARD 20
      CXX_STANDARD_REQUIRED ON
      CXX_EXTENSIONS OFF
      COMPILE_FLAGS "${WARNING_FLAGS}"
      # The library may go into a shared object (a GDExtension).
      POSITION_INDEPENDENT_CODE ON
    )
    target_include_directories(${target} SYSTEM PUBLIC ${GLM_INCLUDE_DIR} ${IMMER_INCLUDE_DIR})
    if(NOT GLM_FOUND)
        add_dependencies(${target} glm)
    endif()
    if(NOT IMMER_FOUND)
        add_dependencies(${target} immer)
    endif()
endforeach()
target_link_libraries(mm_global PUBLIC Qt6::Core mumetext mumesync coverage_config)
target_link_libraries(mm_map PUBLIC mm_global Qt6::Core coverage_config)
add_dependencies(mumecore mm_global mm_map)
add_dependencies(mm_map mm_global)

if(WITH_ZLIB)
    target_include_directories(mumecore SYSTEM PUBLIC ${ZLIB_INCLUDE_DIRS})
    target_link_libraries(mumecore PUBLIC ${ZLIB_LIBRARIES})
    if(NOT ZLIB_FOUND)
        add_dependencies(mumecore zlib)
    endif()
endif()

if(NOT WITH_STANDALONE)
    return()
endif()

if(WIN32)
    target_link_libraries(mmapper-core PRIVATE ws2_32)
endif()

if(WITH_OPENSSL)
    target_include_directories(mmapper-core SYSTEM PUBLIC ${OPENSSL_INCLUDE_DIR})
    target_link_libraries(mmapper-core PUBLIC ${OPENSSL_LIBRARIES})
    if(NOT OPENSSL_FOUND)
        add_dependencies(mmapper-core openssl)
    endif()
endif()

if(WITH_WEBSOCKET OR WITH_FRONTEND)
    target_link_libraries(mmapper-core PUBLIC Qt6::WebSockets)
endif()

if(USE_TIDY)
    find_program(
        CLANG_TIDY_EXE
        NAMES clang-tidy clang-tidy-6.0
        DOC "Path to clang-tidy executable"
        PATHS /usr/local/opt/llvm/bin
        )
    if(NOT CLANG_TIDY_EXE)
        message(FATAL_ERROR "clang-tidy not found: use `-DUSE_TIDY=OFF` to disable")
    else()
        message(STATUS "clang-tidy found: ${CLANG_TIDY_EXE}")
        set_target_properties(mmapper-core PROPERTIES CXX_CLANG_TIDY "${CLANG_TIDY_EXE}")
    endif()
endif()

if(USE_IWYU)
    find_program(IWYU_EXE
        NAMES include-what-you-use iwyu
        DOC "Path to iwyu executable"
        )
    if(NOT IWYU_EXE)
        message(FATAL_ERROR "Could not find IWYU: use `-DUSE_IWYU=OFF` to disable")
    else()
        message(STATUS "Found IWYU: ${IWYU_EXE}")
        set(IWYU_MAP_FILE "${PROJECT_SOURCE_DIR}/iwyu-mapping.imp")
        set_target_properties(mmapper-core PROPERTIES
            CXX_INCLUDE_WHAT_YOU_USE "${IWYU_EXE};-Xiwyu;--mapping_file=${IWYU_MAP_FILE}")
    endif()
endif()

install(TARGETS mmapper-core RUNTIME DESTINATION bin)
