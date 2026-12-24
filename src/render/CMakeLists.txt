add_library(aster_render STATIC
    src/display_list.cpp)

target_include_directories(aster_render
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
        $<INSTALL_INTERFACE:include>)

target_link_libraries(aster_render PUBLIC aster_base aster_layout aster_compile_options)
aster_assert_offline(aster_render)
