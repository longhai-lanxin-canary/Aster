# Aster 构建选项与配置摘要

include_guard(GLOBAL)

option(ASTER_BUILD_TESTS "构建单元测试" ON)
option(ASTER_BUILD_TOOLS "构建无头 CLI (asterc)" ON)
option(ASTER_BUILD_SYNC "构建独立同步进程 (aster-sync)" ON)
option(ASTER_BUILD_UI "构建 Qt 桌面外壳" AUTO)
option(ASTER_WARNINGS_AS_ERRORS "将编译警告视为错误" ON)
option(ASTER_SANITIZERS "启用 ASan/UBSan（仅 Debug，GCC/Clang）" OFF)
option(ASTER_OFFLINE_AUDIT "启用链接期符号离线审计" ON)

set(ASTER_QT_MIN_VERSION "6.8" CACHE STRING "Qt6 最低版本")

function(aster_print_config_summary)
    message(STATUS "")
    message(STATUS "=== Aster ${PROJECT_VERSION} 配置摘要 ===")
    message(STATUS "  C++ 标准       : ${CMAKE_CXX_STANDARD} (cxx_std_20)")
    message(STATUS "  构建类型       : ${CMAKE_BUILD_TYPE}")
    message(STATUS "  单元测试       : ${ASTER_BUILD_TESTS}")
    message(STATUS "  无头 CLI       : ${ASTER_BUILD_TOOLS}")
    message(STATUS "  同步进程       : ${ASTER_BUILD_SYNC}")
    message(STATUS "  Qt 桌面外壳    : ${ASTER_BUILD_UI} (实际: ${ASTER_UI_ENABLED})")
    message(STATUS "  离线符号审计   : ${ASTER_OFFLINE_AUDIT}")
    message(STATUS "  警告视为错误   : ${ASTER_WARNINGS_AS_ERRORS}")
    message(STATUS "=======================================")
    message(STATUS "")
endfunction()
