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

constexpr std::string_view kDocXml =
    "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\n"
    "<w:document xmlns:w=\"http://schemas.openxmlformats.org/wordprocessingml/2006/main\">"
    "<w:body>"
    "<w:tbl><w:tblPr><w:tblStyle w:val=\"TableGrid\"/></w:tblPr>"
    "<w:tblGrid><w:gridCol w:w=\"4500\"/><w:gridCol w:w=\"4500\"/></w:tblGrid>"
    "<w:tr>"
    "<w:tc><w:tcPr><w:tcW w:w=\"4500\"/></w:tcPr>"
    "<w:p><w:r><w:t>P1</w:t></w:r></w:p>"
    "<w:p><w:r><w:t>P2</w:t></w:r></w:p></w:tc>"
    "<w:tc><w:tcPr><w:tcW w:w=\"4500\"/></w:tcPr>"
    "<w:p><w:r><w:t>Q1</w:t></w:r></w:p></w:tc>"
    "</w:tr></w:tbl>"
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

std::vector<std::string> cell_para_texts(const DocxEditor& editor, NodeId cell_id) {
    std::vector<std::string> out;
    const auto* cell = editor.document().node(cell_id);
    if (cell == nullptr) return out;
    for (const auto pid : cell->children()) {
        const auto* p = editor.document().node(pid);
        if (p == nullptr || p->kind() != aster::model::NodeKind::Paragraph) continue;
        if (p->children().empty()) { out.emplace_back(); continue; }
        const auto* run = editor.document().node(p->children()[0]);
        const auto* t = run == nullptr ? nullptr : run->properties().get_as<std::string>("text");
        out.push_back(t ? *t : std::string{});
    }
    return out;
}

void test_insert_paragraph_in_cell() {
    const auto zip = make_docx();
    auto imported = import_docx(ByteView{zip.data(), zip.size()});
    ASTER_CHECK(imported.has_value());
    if (!imported) return;
    DocxEditor editor{std::move(imported.value())};
    const auto cell = editor.cell_at(
        editor.row_at(editor.modelled_table(0).value(), 0).value(), 0);
    ASTER_CHECK(cell.has_value());
    if (!cell) return;
    const auto added = editor.insert_paragraph_in_cell(cell.value(), 1, "P1.5 & <new>");
    ASTER_CHECK(added.has_value());
    const auto texts = cell_para_texts(editor, cell.value());
    ASTER_CHECK(texts.size() == 3);
    ASTER_CHECK(texts[0] == "P1" && texts[1] == "P1.5 & <new>" && texts[2] == "P2");
    const auto saved = editor.save();
    ASTER_CHECK(saved.has_value());
    if (!saved) return;
    const auto xml = doc_xml(saved.value());
    ASTER_CHECK(xml.find("<w:t>P1.5 &amp; &lt;new&gt;</w:t>") != std::string::npos);
    ASTER_CHECK(xml.find("<w:t>P1</w:t>") != std::string::npos);
    ASTER_CHECK(xml.find("<w:t>P2</w:t>") != std::string::npos);
    ASTER_CHECK(xml.find("<w:t>Q1</w:t>") != std::string::npos);
    ASTER_CHECK(xml.find("<w:tcW w:w=\"4500\"/>") != std::string::npos);
    auto re = import_docx(ByteView{saved.value().data(), saved.value().size()});
    ASTER_CHECK(re.has_value());
    if (re) {
        ASTER_CHECK(re.value().stats.modelled_paragraphs == 4);
        ASTER_CHECK(re.value().stats.dropped == 0);
        ASTER_CHECK(re.value().stats.package_coverage_complete());
        DocxEditor reeditor{std::move(re.value())};
        const auto c0 = reeditor.cell_at(
            reeditor.row_at(reeditor.modelled_table(0).value(), 0).value(), 0);
        ASTER_CHECK(c0.has_value());
        if (c0) {
            const auto rt = cell_para_texts(reeditor, c0.value());
            ASTER_CHECK(rt.size() == 3 && rt[1] == "P1.5 & <new>");
        }
    }
}

void test_erase_paragraph_in_cell() {
    const auto zip = make_docx();
    auto imported = import_docx(ByteView{zip.data(), zip.size()});
    ASTER_CHECK(imported.has_value());
    if (!imported) return;
    DocxEditor editor{std::move(imported.value())};
    const auto cell = editor.cell_at(
        editor.row_at(editor.modelled_table(0).value(), 0).value(), 0);
    ASTER_CHECK(cell.has_value());
    if (!cell) return;
    const auto first = editor.document().node(cell.value())->children()[0];
    ASTER_CHECK(editor.erase_paragraph_in_cell(first).has_value());
    const auto saved = editor.save();
    ASTER_CHECK(saved.has_value());
    if (!saved) return;
    const auto xml = doc_xml(saved.value());
    ASTER_CHECK(xml.find("<w:t>P1</w:t>") == std::string::npos);
    ASTER_CHECK(xml.find("<w:t>P2</w:t>") != std::string::npos);
    ASTER_CHECK(xml.find("<w:t>Q1</w:t>") != std::string::npos);
    auto re = import_docx(ByteView{saved.value().data(), saved.value().size()});
    ASTER_CHECK(re.has_value());
    if (re) {
        ASTER_CHECK(re.value().stats.modelled_paragraphs == 2);
        ASTER_CHECK(re.value().stats.dropped == 0);
        ASTER_CHECK(re.value().stats.package_coverage_complete());
    }
}

void test_erase_last_paragraph_rejected() {
    const auto zip = make_docx();
    auto imported = import_docx(ByteView{zip.data(), zip.size()});
    ASTER_CHECK(imported.has_value());
    if (!imported) return;
    DocxEditor editor{std::move(imported.value())};
    const auto cell1 = editor.cell_at(
        editor.row_at(editor.modelled_table(0).value(), 0).value(), 1);
    ASTER_CHECK(cell1.has_value());
    if (!cell1) return;
    const auto only = editor.document().node(cell1.value())->children()[0];
    const auto bad = editor.erase_paragraph_in_cell(only);
    ASTER_CHECK(!bad.has_value());
    ASTER_CHECK(bad.error().code == ErrorCode::UnsupportedFormat);
    ASTER_CHECK(editor.is_clean());
    ASTER_CHECK(editor.document().node(only) != nullptr);
}

void test_mixed_cell_paragraph_and_table_edits() {
    const auto zip = make_docx();
    auto imported = import_docx(ByteView{zip.data(), zip.size()});
    ASTER_CHECK(imported.has_value());
    if (!imported) return;
    DocxEditor editor{std::move(imported.value())};
    const auto table = editor.modelled_table(0).value();
    const auto row = editor.row_at(table, 0).value();
    const auto cell0 = editor.cell_at(row, 0).value();
    const auto cell1 = editor.cell_at(row, 1).value();
    // 修改保留段落文本 + 单元格内删除段落 + 单元格内插入段落 + 表格插入单元格
    ASTER_CHECK(editor.set_paragraph_text(
        editor.document().node(cell0)->children()[1], "P2 & edited").has_value());
    ASTER_CHECK(editor.erase_paragraph_in_cell(
        editor.document().node(cell0)->children()[0]).has_value());
    ASTER_CHECK(editor.insert_paragraph_in_cell(cell1, 1, "Q2 added").has_value());
    ASTER_CHECK(editor.insert_cell(row, 2, "R1").has_value());
    const auto saved = editor.save();
    ASTER_CHECK(saved.has_value());
    if (!saved) return;
    const auto xml = doc_xml(saved.value());
    ASTER_CHECK(xml.find("<w:t>P1</w:t>") == std::string::npos);
    ASTER_CHECK(xml.find("<w:t>P2 &amp; edited</w:t>") != std::string::npos);
    ASTER_CHECK(xml.find("<w:t>Q1</w:t>") != std::string::npos);
    ASTER_CHECK(xml.find("<w:t>Q2 added</w:t>") != std::string::npos);
    ASTER_CHECK(xml.find("<w:t>R1</w:t>") != std::string::npos);
    auto re = import_docx(ByteView{saved.value().data(), saved.value().size()});
    ASTER_CHECK(re.has_value());
    if (re) {
        ASTER_CHECK(re.value().stats.modelled_cells == 3);
        ASTER_CHECK(re.value().stats.modelled_paragraphs == 4);  // 原 3 - 删 1 + 插 1 + 新单元格 1
        ASTER_CHECK(re.value().stats.dropped == 0);
        ASTER_CHECK(re.value().stats.package_coverage_complete());
        ASTER_CHECK(re.value().package.verify_preserved(re.value().bag));
    }
}

} // namespace

void register_docx_cell_paragraph_tests() {
    ASTER_CASE("docx 单元格内插入段落", test_insert_paragraph_in_cell);
    ASTER_CASE("docx 单元格内删除段落", test_erase_paragraph_in_cell);
    ASTER_CASE("docx 拒绝删除单元格最后一个段落", test_erase_last_paragraph_rejected);
    ASTER_CASE("docx 单元格段落与表格结构混合编辑", test_mixed_cell_paragraph_and_table_edits);
}
