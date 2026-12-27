#include "test_framework.hpp"

#include <aster/format/docx_editor.hpp>
#include <aster/format/docx_exporter.hpp>
#include <aster/format/docx_importer.hpp>
#include <aster/format/opc_package.hpp>

#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

using aster::base::as_bytes;
using aster::base::as_string;
using aster::base::ByteBuffer;
using aster::base::ByteView;
using aster::base::ErrorCode;
using aster::base::NodeId;
using aster::format::DocxEditor;
using aster::format::OpcPackage;
using aster::format::OpcPart;
using aster::format::default_opc_container;
using aster::format::import_docx;
using aster::model::PropertyValue;

constexpr std::string_view kDocXml =
    "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\n"
    "<w:document xmlns:w=\"http://schemas.openxmlformats.org/wordprocessingml/2006/main\">"
    "<w:body>"
    "<w:p><w:r><w:t>Before table</w:t></w:r></w:p>"
    "<w:tbl><w:tblPr><w:tblStyle w:val=\"TableGrid\"/></w:tblPr>"
    "<w:tblGrid><w:gridCol w:w=\"4500\"/><w:gridCol w:w=\"4500\"/></w:tblGrid>"
    "<w:tr><w:trPr><w:tblHeader/></w:trPr>"
    "<w:tc><w:tcPr><w:tcW w:w=\"4500\"/></w:tcPr><w:p><w:r><w:t>A1</w:t></w:r></w:p></w:tc>"
    "<w:tc><w:tcPr><w:tcW w:w=\"4500\"/></w:tcPr><w:p><w:r><w:t>B1</w:t></w:r></w:p></w:tc>"
    "</w:tr>"
    "<w:tr>"
    "<w:tc><w:tcPr><w:tcW w:w=\"4500\"/></w:tcPr><w:p><w:r><w:t>A2</w:t></w:r></w:p></w:tc>"
    "<w:tc><w:tcPr><w:tcW w:w=\"4500\"/></w:tcPr><w:p><w:r><w:t>B2</w:t></w:r></w:p></w:tc>"
    "</w:tr></w:tbl>"
    "<w:p><w:r><w:t>After table</w:t></w:r></w:p>"
    "</w:body></w:document>";

void add_part(OpcPackage& pkg, std::string_view name, std::string_view content) {
    OpcPart part;
    part.name = std::string(name);
    const auto v = as_bytes(content);
    part.bytes.assign(v.begin(), v.end());
    part.compression_method = 8;
    (void)pkg.add_part(std::move(part));
}

ByteBuffer make_docx() {
    OpcPackage pkg;
    add_part(pkg, "[Content_Types].xml", "<Types/>");
    add_part(pkg, "_rels/.rels", "<Relationships/>");
    add_part(pkg, "word/document.xml", kDocXml);
    return default_opc_container().pack(pkg).value();
}

std::string doc_xml(const ByteBuffer& zip) {
    const auto pkg = default_opc_container().unpack(ByteView{zip.data(), zip.size()});
    if (!pkg) return {};
    const auto* p = pkg.value().part("word/document.xml");
    return p == nullptr ? std::string{}
                        : std::string{as_string(ByteView{p->bytes.data(), p->bytes.size()})};
}

void check_reimport_structure(const ByteBuffer& zip, std::size_t rows, std::size_t cells) {
    const auto re = import_docx(ByteView{zip.data(), zip.size()});
    ASTER_CHECK(re.has_value());
    if (!re) return;
    ASTER_CHECK(re.value().stats.modelled_tables == 1);
    ASTER_CHECK(re.value().stats.modelled_rows == rows);
    ASTER_CHECK(re.value().stats.modelled_cells == cells);
    ASTER_CHECK(re.value().stats.dropped == 0);
    ASTER_CHECK(re.value().stats.package_coverage_complete());
    ASTER_CHECK(re.value().package.verify_preserved(re.value().bag));
}

void test_insert_row() {
    const auto zip = make_docx();
    auto imported = import_docx(ByteView{zip.data(), zip.size()});
    ASTER_CHECK(imported.has_value());
    if (!imported) return;
    DocxEditor editor{std::move(imported.value())};
    const auto table = editor.modelled_table(0);
    ASTER_CHECK(table.has_value());
    if (!table) return;
    const auto row = editor.insert_row(table.value(), 1, 2);
    ASTER_CHECK(row.has_value());
    ASTER_CHECK(editor.dirty_span_count() == 1);
    const auto saved = editor.save();
    ASTER_CHECK(saved.has_value());
    if (!saved) return;
    const auto xml = doc_xml(saved.value());
    ASTER_CHECK(xml.find("<w:tblStyle w:val=\"TableGrid\"/>") != std::string::npos);
    ASTER_CHECK(xml.find("<w:tblHeader/>") != std::string::npos);
    ASTER_CHECK(xml.find("<w:t>A1</w:t>") != std::string::npos);
    ASTER_CHECK(xml.find("<w:t>B1</w:t>") != std::string::npos);
    ASTER_CHECK(xml.find("<w:t>A2</w:t>") != std::string::npos);
    ASTER_CHECK(xml.find("<w:t>B2</w:t>") != std::string::npos);
    ASTER_CHECK(xml.find("<w:t>Before table</w:t>") != std::string::npos);
    check_reimport_structure(saved.value(), 3, 6);
}

void test_erase_row() {
    const auto zip = make_docx();
    auto imported = import_docx(ByteView{zip.data(), zip.size()});
    ASTER_CHECK(imported.has_value());
    if (!imported) return;
    DocxEditor editor{std::move(imported.value())};
    const auto table = editor.modelled_table(0);
    ASTER_CHECK(table.has_value());
    if (!table) return;
    const auto row0 = editor.row_at(table.value(), 0);
    ASTER_CHECK(row0.has_value());
    if (!row0) return;
    ASTER_CHECK(editor.erase_row(row0.value()).has_value());
    const auto saved = editor.save();
    ASTER_CHECK(saved.has_value());
    if (!saved) return;
    const auto xml = doc_xml(saved.value());
    ASTER_CHECK(xml.find("<w:t>A1</w:t>") == std::string::npos);
    ASTER_CHECK(xml.find("<w:t>B1</w:t>") == std::string::npos);
    ASTER_CHECK(xml.find("<w:tblHeader/>") == std::string::npos);
    ASTER_CHECK(xml.find("<w:t>A2</w:t>") != std::string::npos);
    ASTER_CHECK(xml.find("<w:t>B2</w:t>") != std::string::npos);
    ASTER_CHECK(xml.find("<w:t>After table</w:t>") != std::string::npos);
    check_reimport_structure(saved.value(), 1, 2);
}

void test_insert_cell() {
    const auto zip = make_docx();
    auto imported = import_docx(ByteView{zip.data(), zip.size()});
    ASTER_CHECK(imported.has_value());
    if (!imported) return;
    DocxEditor editor{std::move(imported.value())};
    const auto row0 = editor.row_at(editor.modelled_table(0).value(), 0);
    ASTER_CHECK(row0.has_value());
    if (!row0) return;
    ASTER_CHECK(editor.insert_cell(row0.value(), 1, "C1 & <new>").has_value());
    const auto saved = editor.save();
    ASTER_CHECK(saved.has_value());
    if (!saved) return;
    const auto xml = doc_xml(saved.value());
    ASTER_CHECK(xml.find("<w:t>C1 &amp; &lt;new&gt;</w:t>") != std::string::npos);
    ASTER_CHECK(xml.find("<w:t>A1</w:t>") != std::string::npos);
    ASTER_CHECK(xml.find("<w:t>B1</w:t>") != std::string::npos);
    ASTER_CHECK(xml.find("<w:t>A2</w:t>") != std::string::npos);
    check_reimport_structure(saved.value(), 2, 5);
}

void test_erase_cell() {
    const auto zip = make_docx();
    auto imported = import_docx(ByteView{zip.data(), zip.size()});
    ASTER_CHECK(imported.has_value());
    if (!imported) return;
    DocxEditor editor{std::move(imported.value())};
    const auto cell = editor.cell_at(
        editor.row_at(editor.modelled_table(0).value(), 0).value(), 0);
    ASTER_CHECK(cell.has_value());
    if (!cell) return;
    ASTER_CHECK(editor.erase_cell(cell.value()).has_value());
    const auto saved = editor.save();
    ASTER_CHECK(saved.has_value());
    if (!saved) return;
    const auto xml = doc_xml(saved.value());
    ASTER_CHECK(xml.find("<w:t>A1</w:t>") == std::string::npos);
    ASTER_CHECK(xml.find("<w:t>B1</w:t>") != std::string::npos);
    ASTER_CHECK(xml.find("<w:t>A2</w:t>") != std::string::npos);
    check_reimport_structure(saved.value(), 2, 3);
}

void test_cell_property_patch() {
    const auto zip = make_docx();
    auto imported = import_docx(ByteView{zip.data(), zip.size()});
    ASTER_CHECK(imported.has_value());
    if (!imported) return;
    DocxEditor editor{std::move(imported.value())};
    const auto cell = editor.cell_at(
        editor.row_at(editor.modelled_table(0).value(), 0).value(), 0);
    ASTER_CHECK(cell.has_value());
    if (!cell) return;
    ASTER_CHECK(editor.set_cell_property(cell.value(), "table:column-span",
                                         PropertyValue{std::string{"2"}}).has_value());
    ASTER_CHECK(editor.set_cell_property(cell.value(), "table:row-merge",
                                         PropertyValue{std::string{"restart"}}).has_value());
    const auto saved = editor.save();
    ASTER_CHECK(saved.has_value());
    if (!saved) return;
    const auto xml = doc_xml(saved.value());
    ASTER_CHECK(xml.find("<w:gridSpan w:val=\"2\"/>") != std::string::npos);
    ASTER_CHECK(xml.find("<w:vMerge w:val=\"restart\"/>") != std::string::npos);
    ASTER_CHECK(xml.find("<w:tcW w:w=\"4500\"/>") != std::string::npos);
    ASTER_CHECK(xml.find("<w:t>A1</w:t>") != std::string::npos);
    auto re = import_docx(ByteView{saved.value().data(), saved.value().size()});
    ASTER_CHECK(re.has_value());
    if (re) {
        DocxEditor reeditor{std::move(re.value())};
        const auto c = reeditor.cell_at(
            reeditor.row_at(reeditor.modelled_table(0).value(), 0).value(), 0);
        ASTER_CHECK(c.has_value());
        if (c) {
            const auto* cell_node = reeditor.document().node(c.value());
            ASTER_CHECK(*cell_node->properties().get_as<std::string>("table:column-span") == "2");
            ASTER_CHECK(*cell_node->properties().get_as<std::string>("table:row-merge") == "restart");
        }
    }
}

void test_mixed_table_and_cell_text_edits() {
    const auto zip = make_docx();
    auto imported = import_docx(ByteView{zip.data(), zip.size()});
    ASTER_CHECK(imported.has_value());
    if (!imported) return;
    DocxEditor editor{std::move(imported.value())};
    const auto table = editor.modelled_table(0).value();
    const auto row0 = editor.row_at(table, 0).value();
    const auto cell_b1 = editor.cell_at(row0, 1).value();
    // 修改保留单元格文本 + 删除单元格 + 插入行
    ASTER_CHECK(editor.set_paragraph_text(
        editor.document().node(cell_b1)->children()[0], "B1 & edited").has_value());
    ASTER_CHECK(editor.erase_cell(editor.cell_at(row0, 0).value()).has_value());
    ASTER_CHECK(editor.insert_row(table, 2, 1).has_value());
    const auto saved = editor.save();
    ASTER_CHECK(saved.has_value());
    if (!saved) return;
    const auto xml = doc_xml(saved.value());
    ASTER_CHECK(xml.find("<w:t>B1 &amp; edited</w:t>") != std::string::npos);
    ASTER_CHECK(xml.find("<w:t>A1</w:t>") == std::string::npos);
    ASTER_CHECK(xml.find("<w:t>A2</w:t>") != std::string::npos);
    ASTER_CHECK(xml.find("<w:t>B2</w:t>") != std::string::npos);
    check_reimport_structure(saved.value(), 3, 4);  // 原 4 - 删 1 + 新行 1
}

void test_table_edit_rejections() {
    const auto zip = make_docx();
    auto imported = import_docx(ByteView{zip.data(), zip.size()});
    ASTER_CHECK(imported.has_value());
    if (!imported) return;
    DocxEditor editor{std::move(imported.value())};
    ASTER_CHECK(!editor.modelled_table(9).has_value());
    const auto table = editor.modelled_table(0).value();
    ASTER_CHECK(!editor.row_at(table, 9).has_value());
    const auto cell = editor.cell_at(editor.row_at(table, 0).value(), 0).value();
    const auto bad = editor.set_cell_property(cell, "fo:unknown",
                                              PropertyValue{std::string{"x"}});
    ASTER_CHECK(!bad.has_value());
    ASTER_CHECK(bad.error().code == ErrorCode::UnsupportedFormat);
    ASTER_CHECK(editor.is_clean());
}

} // namespace

void register_docx_table_structural_tests() {
    ASTER_CASE("docx 表格插入行", test_insert_row);
    ASTER_CASE("docx 表格删除行", test_erase_row);
    ASTER_CASE("docx 表格插入单元格", test_insert_cell);
    ASTER_CASE("docx 表格删除单元格", test_erase_cell);
    ASTER_CASE("docx 表格单元格属性补丁", test_cell_property_patch);
    ASTER_CASE("docx 表格结构与单元格文本混合编辑", test_mixed_table_and_cell_text_edits);
    ASTER_CASE("docx 表格编辑的拒绝边界", test_table_edit_rejections);
}
