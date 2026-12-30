add_executable(aster_unit_tests
    unit/main.cpp
    unit/base_test.cpp
    unit/model_test.cpp
    unit/format_test.cpp
    unit/docx_import_test.cpp
    unit/docx_edit_test.cpp
    unit/docx_table_test.cpp
    unit/docx_section_test.cpp
    unit/docx_multipart_test.cpp
    unit/docx_structural_test.cpp
    unit/docx_paragraph_test.cpp
    unit/docx_table_structural_test.cpp
    unit/docx_cell_paragraph_test.cpp
    unit/sync_test.cpp
    unit/sync_s1_test.cpp
    unit/sync_bundle_test.cpp
    unit/sync_library_test.cpp
    unit/prefs_db_test.cpp
    unit/prefs_sync_test.cpp
    unit/trust_db_test.cpp
    unit/sync_lan_test.cpp
    unit/interface_policy_test.cpp
    unit/tls_policy_test.cpp
    unit/tls_trust_test.cpp
    unit/oob_pairing_test.cpp
    unit/multicast_test.cpp
    unit/layout_test.cpp
    unit/formula_test.cpp
    unit/edit_test.cpp)

target_link_libraries(aster_unit_tests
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
        aster_sync_core
        aster_compile_options)

target_include_directories(aster_unit_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/unit)

add_test(NAME aster_unit_tests COMMAND aster_unit_tests)
