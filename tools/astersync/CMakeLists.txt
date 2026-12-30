# ADR-017: platform-native TLS backend. Linux uses the system OpenSSL; Windows and
# macOS will use Schannel / Security.framework and fail closed until they land.
# The TLS library is linked only into aster-sync (SYNC class), never into CORE.
set(ASTER_SYNC_TLS_SOURCES platform_tls_stub.cpp)
set(ASTER_SYNC_TLS_FOUND FALSE)
if(NOT WIN32 AND NOT APPLE)
    find_package(OpenSSL 3.0 QUIET)
    if(OpenSSL_FOUND)
        set(ASTER_SYNC_TLS_SOURCES platform_tls_openssl.cpp)
        set(ASTER_SYNC_TLS_FOUND TRUE)
    endif()
endif()

if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    set(ASTER_SYNC_BT_OOB_SOURCES bluetooth_oob_linux.cpp)
else()
    set(ASTER_SYNC_BT_OOB_SOURCES bluetooth_oob_stub.cpp)
endif()

add_executable(aster_sync
    main.cpp
    bluetooth_oob.cpp
    ${ASTER_SYNC_BT_OOB_SOURCES}
    lan_interface.cpp
    lan_socket.cpp
    lan_link.cpp
    lan_server.cpp
    ${ASTER_SYNC_TLS_SOURCES})

target_link_libraries(aster_sync
    PRIVATE
        aster_sync_core
        aster_base
        aster_platform
        aster_compile_options)

if(ASTER_SYNC_TLS_FOUND)
    target_link_libraries(aster_sync PRIVATE OpenSSL::SSL OpenSSL::Crypto)
endif()

if(WIN32)
    target_link_libraries(aster_sync PRIVATE ws2_32 iphlpapi)
endif()

set_target_properties(aster_sync PROPERTIES OUTPUT_NAME "aster-sync")

# S3 起 aster-sync 是唯一允许本地链路 API 的进程（ADR-013）：
# socket 代码只存在于本目录，文档核心与 aster_sync_core 仍保持零网络符号。
# 分类为 SYNC，由 check_symbols.py 的本地链路白名单按目标精确放行。
aster_assert_offline(aster_sync)
aster_classify_offline_target(aster_sync SYNC)
