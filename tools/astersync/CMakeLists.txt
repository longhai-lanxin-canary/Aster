add_executable(aster_sync main.cpp)

target_link_libraries(aster_sync
    PRIVATE
        aster_sync_core
        aster_base
        aster_platform
        aster_compile_options)

set_target_properties(aster_sync PROPERTIES OUTPUT_NAME "aster-sync")

# S0 阶段 aster-sync 是纯数据/策略进程，尚未引入任何 socket。
# 分类为 SYNC 供后续 S1 起使用「仅本地 API」白名单门禁；当前仍执行严格扫描。
aster_assert_offline(aster_sync)
aster_classify_offline_target(aster_sync SYNC)
