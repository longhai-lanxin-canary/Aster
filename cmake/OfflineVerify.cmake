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
