add_library(aster_model STATIC
    src/document.cpp
    src/node.cpp
    src/property.cpp)

target_include_directories(aster_model
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
        $<INSTALL_INTERFACE:include>)

target_link_libraries(aster_model PUBLIC aster_base aster_compile_options)
aster_assert_offline(aster_model)
