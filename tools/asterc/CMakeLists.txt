add_executable(asterc main.cpp)

target_link_libraries(asterc
    PRIVATE
        aster_base
        aster_font
        aster_platform
        aster_model
        aster_formula
        aster_layout
        aster_render
        aster_format
        aster_edit
        aster_compile_options)

aster_assert_offline(asterc)
