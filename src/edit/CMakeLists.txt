add_library(aster_edit STATIC
    src/command.cpp)

target_include_directories(aster_edit
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
        $<INSTALL_INTERFACE:include>)

target_link_libraries(aster_edit PUBLIC aster_base aster_compile_options)
aster_assert_offline(aster_edit)
