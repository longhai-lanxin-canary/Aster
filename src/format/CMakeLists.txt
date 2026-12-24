add_library(aster_format STATIC
    src/codec.cpp
    src/docx_editor.cpp
    src/docx_exporter.cpp
    src/docx_importer.cpp
    src/opc_container.cpp
    src/opc_package.cpp
    src/preserve_bag.cpp
    src/xml_scanner.cpp)

target_include_directories(aster_format
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
        $<INSTALL_INTERFACE:include>
    PRIVATE
        ${CMAKE_SOURCE_DIR}/third_party/miniz)

target_link_libraries(aster_format PUBLIC aster_base aster_model aster_miniz aster_compile_options)
aster_assert_offline(aster_format)
