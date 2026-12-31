add_library(aster_layout STATIC
    src/engine.cpp
    src/writer_layout.cpp)

target_include_directories(aster_layout
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
        $<INSTALL_INTERFACE:include>)

target_link_libraries(aster_layout PUBLIC aster_base aster_model aster_font aster_compile_options)
aster_assert_offline(aster_layout)
