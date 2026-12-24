add_library(aster_formula STATIC
    src/engine.cpp)

target_include_directories(aster_formula
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
        $<INSTALL_INTERFACE:include>)

target_link_libraries(aster_formula PUBLIC aster_base aster_compile_options)
aster_assert_offline(aster_formula)
