add_executable(aster_sync
    main.cpp
    lan_interface.cpp
    lan_socket.cpp
    lan_link.cpp
    lan_server.cpp)

target_link_libraries(aster_sync
    PRIVATE
        aster_sync_core
        aster_base
        aster_platform
        aster_compile_options)

if(WIN32)
    target_link_libraries(aster_sync PRIVATE ws2_32 iphlpapi)
endif()

set_target_properties(aster_sync PROPERTIES OUTPUT_NAME "aster-sync")

# S3 起 aster-sync 是唯一允许本地链路 API 的进程（ADR-013）：
# socket 代码只存在于本目录，文档核心与 aster_sync_core 仍保持零网络符号。
# 分类为 SYNC，由 check_symbols.py 的本地链路白名单按目标精确放行。
aster_assert_offline(aster_sync)
aster_classify_offline_target(aster_sync SYNC)
