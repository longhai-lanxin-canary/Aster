# 离线约束的构建期检查
#
# P1「离线是构建产物」的工程化保证之一：
# 任何链接到 libaster 的目标都不允许引入网络符号。
# 完整的运行时与 CI 校验见 tools/offline-check/。

include_guard(GLOBAL)

set(ASTER_FORBIDDEN_SYMBOLS
    "socket" "connect" "bind" "listen" "accept" "send" "recv"
    "getaddrinfo" "gethostbyname" "curl_easy_perform" "QtNetwork"
    CACHE INTERNAL "Aster 禁止链接的网络符号")

function(aster_assert_offline target)
    if(NOT ASTER_OFFLINE_AUDIT)
        return()
    endif()
    if(NOT TARGET ${target})
        message(FATAL_ERROR "aster_assert_offline: 目标 ${target} 不存在")
    endif()
    # 在目标上打标记，供 CI 阶段的符号扫描脚本读取目标清单
    set_property(GLOBAL APPEND PROPERTY ASTER_OFFLINE_TARGETS ${target})
endfunction()

# ADR-013：目标分为 CORE（文档核心，永久零网络符号）与 SYNC（aster-sync 进程，
# 仅允许本地链路 API）。S0 阶段 SYNC 白名单为空，两者审计口径相同；S1 起放宽 SYNC。
function(aster_classify_offline_target target class)
    if(NOT ASTER_OFFLINE_AUDIT)
        return()
    endif()
    if(NOT class STREQUAL "CORE" AND NOT class STREQUAL "SYNC")
        message(FATAL_ERROR "aster_classify_offline_target: class 必须为 CORE 或 SYNC")
    endif()
    set_property(TARGET ${target} PROPERTY ASTER_OFFLINE_CLASS ${class})
    set_property(GLOBAL APPEND PROPERTY ASTER_OFFLINE_${class}_TARGETS ${target})
endfunction()

# 把分类清单写入构建目录，供 tools/offline-check/check_symbols.py 与 CI 读取
function(aster_write_offline_manifest)
    if(NOT ASTER_OFFLINE_AUDIT)
        return()
    endif()
    get_property(core GLOBAL PROPERTY ASTER_OFFLINE_CORE_TARGETS)
    get_property(sync GLOBAL PROPERTY ASTER_OFFLINE_SYNC_TARGETS)
    string(REPLACE ";" "\",\"" core_json "${core}")
    string(REPLACE ";" "\",\"" sync_json "${sync}")
    file(WRITE "${CMAKE_BINARY_DIR}/offline-targets.json"
        "{\"core\":[\"${core_json}\"],\"sync\":[\"${sync_json}\"]}\n")
endfunction()
