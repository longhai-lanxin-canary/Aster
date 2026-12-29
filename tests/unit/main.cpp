#include "test_framework.hpp"

void test_base();
void test_model();
void test_format();
void test_layout();
void test_formula();
void test_edit();
void register_docx_import_tests();
void register_docx_edit_tests();
void register_docx_table_tests();
void register_docx_section_tests();
void register_docx_multipart_tests();
void register_docx_structural_tests();
void register_docx_paragraph_tests();
void register_docx_table_structural_tests();
void register_docx_cell_paragraph_tests();
void register_sync_tests();
void register_sync_s1_tests();
void register_sync_bundle_tests();
void register_sync_library_tests();
void register_sync_prefs_tests();
void register_trust_db_tests();
void register_sync_lan_tests();
void register_multicast_tests();
void register_interface_policy_tests();
void register_tls_policy_tests();
void register_tls_trust_tests();

int main() {
    ASTER_CASE("base: Result / MemoryStorage / bytes_equal", test_base);
    ASTER_CASE("model: UDM tree / Preserved read-only", test_model);
    ASTER_CASE("format: Preserve Bag / CodecRegistry", test_format);
    ASTER_CASE("layout: measure_and_break / paginate", test_layout);
    ASTER_CASE("formula: Excel semantics / errors", test_formula);
    ASTER_CASE("edit: UndoStack / redo branch", test_edit);
    register_docx_import_tests();
    register_docx_edit_tests();
    register_docx_table_tests();
    register_docx_section_tests();
    register_docx_multipart_tests();
    register_docx_structural_tests();
    register_docx_paragraph_tests();
    register_docx_table_structural_tests();
    register_docx_cell_paragraph_tests();
    register_sync_tests();
    register_sync_s1_tests();
    register_sync_bundle_tests();
    register_sync_library_tests();
    register_sync_prefs_tests();
    register_trust_db_tests();
    register_sync_lan_tests();
    register_interface_policy_tests();
    register_tls_policy_tests();
    register_tls_trust_tests();
    register_multicast_tests();
    return ::aster::test::summary();
}
