add_library(aster_platform STATIC
    src/offline_guard.cpp)

target_include_directories(aster_platform
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
        $<INSTALL_INTERFACE:include>)

target_link_libraries(aster_platform PUBLIC aster_base aster_compile_options)
aster_assert_offline(aster_platform)
