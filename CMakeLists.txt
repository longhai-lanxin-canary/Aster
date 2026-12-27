cmake_minimum_required(VERSION 3.20)

project(Aster
    VERSION 0.1.0
    DESCRIPTION "Aster Office — fully offline, open-source office suite"
    LANGUAGES CXX C)

list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/cmake")

include(AsterOptions)
include(OfflineVerify)

add_subdirectory(third_party/miniz)

# ---------------------------------------------------------------------------
# 公共编译选项
# ---------------------------------------------------------------------------
add_library(aster_compile_options INTERFACE)
target_compile_features(aster_compile_options INTERFACE cxx_std_20)
set_target_properties(aster_compile_options PROPERTIES
    CXX_EXTENSIONS OFF)

if(MSVC)
    target_compile_options(aster_compile_options INTERFACE /W4 /permissive- /utf-8)
    if(ASTER_WARNINGS_AS_ERRORS)
        target_compile_options(aster_compile_options INTERFACE /WX)
    endif()
else()
    target_compile_options(aster_compile_options INTERFACE
        -Wall -Wextra -Wpedantic -Wshadow -Wconversion -Wsign-conversion)
    if(ASTER_WARNINGS_AS_ERRORS)
        target_compile_options(aster_compile_options INTERFACE -Werror)
    endif()
endif()

if(ASTER_SANITIZERS)
    include(AsterSanitizers)
    target_link_libraries(aster_compile_options INTERFACE aster_sanitizers)
endif()

# Qt 桌面外壳自动检测：核心库与 CLI 始终保持零 Qt 依赖
if(ASTER_BUILD_UI STREQUAL "ON")
    find_package(Qt6 REQUIRED COMPONENTS Widgets)
    set(ASTER_UI_ENABLED ON)
elseif(ASTER_BUILD_UI STREQUAL "AUTO")
    find_package(Qt6 QUIET COMPONENTS Widgets)
    if(Qt6_FOUND)
        set(ASTER_UI_ENABLED ON)
    else()
        set(ASTER_UI_ENABLED OFF)
    endif()
else()
    set(ASTER_UI_ENABLED OFF)
endif()

# ---------------------------------------------------------------------------
# 分层模块（依赖方向严格向下）
# ---------------------------------------------------------------------------
add_subdirectory(src/base)          # L1 平台基础
add_subdirectory(src/font)          # L1 统一字体栈
add_subdirectory(src/platform_impl) # L1 离线守卫 / 平台实现
add_subdirectory(src/model)         # L2 统一文档模型
add_subdirectory(src/formula)       # L2 公式引擎
add_subdirectory(src/layout)        # L3 排版引擎
add_subdirectory(src/render)        # L3 显示列表
add_subdirectory(src/format)        # 格式适配层 + Preserve Bag
add_subdirectory(src/edit)          # L4 交互编辑
add_subdirectory(src/app)           # L5 应用外壳（可选 Qt）
add_subdirectory(src/sync)           # 同步核心（纯数据层，独立于分层链）

if(ASTER_BUILD_TOOLS)
    add_subdirectory(tools/asterc)
endif()

if(ASTER_BUILD_SYNC)
    add_subdirectory(tools/astersync)
endif()

if(ASTER_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()

# ADR-013：文档核心目标永久归入 CORE（零网络符号）；aster-sync 归入 SYNC（仅本地链路）。
foreach(t aster_base aster_font aster_platform aster_model aster_formula
        aster_layout aster_render aster_format aster_edit aster_shell asterc)
    if(TARGET ${t})
        aster_classify_offline_target(${t} CORE)
    endif()
endforeach()
aster_write_offline_manifest()

aster_print_config_summary()
