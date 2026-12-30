add_library(aster_sync_core STATIC
    src/bundle.cpp
    src/cas_index.cpp
    src/egress_policy.cpp
    src/http_message.cpp
    src/identity.cpp
    src/interface_policy.cpp
    src/ilink_transport.cpp
    src/json.cpp
    src/library_sync.cpp
    src/multicast.cpp
    src/oob_pairing.cpp
    src/prefs_db.cpp
    src/prefs_store.cpp
    src/prefs_sync.cpp
    src/protocol.cpp
    src/trust_db.cpp
    src/tls_policy.cpp
    src/session.cpp
    src/version_vector.cpp)

target_include_directories(aster_sync_core
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
        $<INSTALL_INTERFACE:include>)

# 同步核心为纯数据层：不引入任何网络库、不创建 socket。
# S0 阶段它仍受与文档核心相同的严格离线审计约束。
target_link_libraries(aster_sync_core
    PUBLIC aster_base aster_format aster_compile_options)

aster_assert_offline(aster_sync_core)
aster_classify_offline_target(aster_sync_core CORE)
