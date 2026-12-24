add_library(aster_font STATIC
    src/font_stack.cpp)

target_include_directories(aster_font
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
        $<INSTALL_INTERFACE:include>)

target_link_libraries(aster_font PUBLIC aster_base aster_compile_options)
aster_assert_offline(aster_font)
