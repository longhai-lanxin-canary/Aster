#include "test_framework.hpp"

#include <aster/format/docx_editor.hpp>
#include <aster/format/docx_exporter.hpp>
#include <aster/format/docx_importer.hpp>
#include <aster/format/opc_package.hpp>

#include <algorithm>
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
using aster::format::SpanRole;
using aster::format::default_opc_container;
using aster::format::export_docx_clean;
using aster::format::import_docx;
using aster::model::NodeKind;
using aster::model::NodeState;

constexpr std::string_view kTableXml =
    "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\n"
    "<w:document xmlns:w=\"http://schemas.openxmlformats.org/wordprocessingml/2006/main\">"
    "<w:body>"
    "<w:p><w:r><w:t>before table</w:t></w:r></w:p>"
    "<w:tbl>"
    "<w:tblPr><w:tblStyle w:val=\"TableGrid\"/><w:tblW w:w=\"0\" w:type=\"auto\"/>"
    "<w:jc w:val=\"center\"/></w:tblPr>"
    "<w:tblGrid><w:gridCol w:w=\"4500\"/><w:gridCol w:w=\"4500\"/></w:tblGrid>"
    "<w:tr><w:trPr><w:tblHeader/><w:trHeight w:val=\"420\"/></w:trPr>"
    "<w:tc><w:tcPr><w:tcW w:w=\"4500\" w:type=\"dxa\"/></w:tcPr>"
    "<w:p><w:r><w:t>表头 &amp; A</w:t></w:r></w:p></w:tc>"
    "<w:tc><w:tcPr><w:tcW w:w=\"4500\" w:type=\"dxa\"/></w:tcPr>"
    "<w:p><w:r><w:t>表头 B</w:t></w:r></w:p></w:tc></w:tr>"
    "<w:tr><w:tc><w:tcPr><w:gridSpan w:val=\"2\"/><w:vMerge w:val=\"restart\"/></w:tcPr>"
    "<w:p><w:r><w:rPr><w:b/></w:rPr><w:t>合并单元格 中文</w:t></w:r></w:p></w:tc></w:tr>"
    "</w:tbl>"
    "<w:tbl><w:tblPrEx><w:tblBorders/></w:tblPrEx>"
    "<w:tr><w:tc><w:p><w:r><w:t>nested</w:t></w:r></w:p></w:tc></w:tr></w:tbl>"
    "<w:p><w:r><w:t>after table</w:t></w:r></w:p>"
    "</w:body></w:document>";

ByteBuffer make_docx(std::string_view doc_xml) {
    OpcPackage pkg;
    OpcPart doc;
    doc.name = "word/document.xml";
    const auto dv = as_bytes(doc_xml);
    doc.bytes.assign(dv.begin(), dv.end());
    doc.compression_method = 8;
    (void)pkg.add_part(doc);

    OpcPart rels;
    rels.name = "_rels/.rels";
    constexpr std::string_view rels_xml = "<?xml version=\"1.0\"?><Relationships/>";
    const auto rv = as_bytes(rels_xml);
    rels.bytes.assign(rv.begin(), rv.end());
    rels.compression_method = 8;
    (void)pkg.add_part(rels);
    return default_opc_container().pack(pkg).value();
}

const aster::format::DocumentSpan* table_span(const aster::format::DocxImportResult& r) {
    for (const auto& s : r.spans) {
        if (s.role != SpanRole::BodyElement || s.state != NodeState::Modelled) continue;
        const auto* n = r.document.node(s.node_id);
        if (n != nullptr && n->kind() == NodeKind::Table) return &s;
    }
    return nullptr;
}

void test_table_modelled_tree() {
    const auto zip = make_docx(kTableXml);
    const auto imported = import_docx(ByteView{zip.data(), zip.size()});
    ASTER_CHECK(imported.has_value());
    if (!imported) return;
    const auto& r = imported.value();

    ASTER_CHECK(r.stats.modelled_tables == 1);
    ASTER_CHECK(r.stats.modelled_rows == 2);
    ASTER_CHECK(r.stats.modelled_cells == 3);
    ASTER_CHECK(r.stats.modelled_paragraphs == 5);   // 2 个正文段落 + 3 个单元格段落
    ASTER_CHECK(r.stats.modelled_runs == 5);
    ASTER_CHECK(r.stats.preserved_elements == 1);    // 含 w:tblPrEx 的表格整段降级
    ASTER_CHECK(r.stats.dropped == 0);
    ASTER_CHECK(r.stats.byte_coverage_complete());
    ASTER_CHECK(r.bag.verify_integrity());
    ASTER_CHECK(r.package.verify_preserved(r.bag));
    const auto rebuilt = r.rebuild_document_xml();
    ASTER_CHECK(rebuilt.has_value() && rebuilt.value() == r.original_document_xml);

    const auto* span = table_span(r);
    ASTER_CHECK(span != nullptr);
    if (span == nullptr) return;
    const auto* table = r.document.node(span->node_id);
    ASTER_CHECK(table != nullptr && table->kind() == NodeKind::Table);
    if (table == nullptr) return;
    const auto* style = table->properties().get_as<std::string>("style:id");
    ASTER_CHECK(style != nullptr && *style == "TableGrid");
    const auto* columns = table->properties().get_as<std::int64_t>("table:grid-columns");
    ASTER_CHECK(columns != nullptr && *columns == 2);
    ASTER_CHECK(table->children().size() == 2);

    const auto* row0 = r.document.node(table->children()[0]);
    ASTER_CHECK(row0 != nullptr && row0->kind() == NodeKind::TableRow);
    if (row0 == nullptr) return;
    ASTER_CHECK(row0->properties().get_as<std::string>("fo:height") != nullptr);
    ASTER_CHECK(*row0->properties().get_as<std::string>("fo:height") == "420");
    ASTER_CHECK(row0->properties().contains("table:header-row"));
    ASTER_CHECK(row0->children().size() == 2);

    const auto* cell0 = r.document.node(row0->children()[0]);
    ASTER_CHECK(cell0 != nullptr && cell0->kind() == NodeKind::TableCell);
    if (cell0 == nullptr) return;
    const auto* width = cell0->properties().get_as<std::string>("fo:width");
    ASTER_CHECK(width != nullptr && *width == "4500");
    ASTER_CHECK(cell0->children().size() == 1);
    const auto* para = r.document.node(cell0->children()[0]);
    ASTER_CHECK(para != nullptr && para->kind() == NodeKind::Paragraph);
    if (para == nullptr || para->children().empty()) return;
    const auto* run = r.document.node(para->children()[0]);
    ASTER_CHECK(run != nullptr && run->kind() == NodeKind::Run);
    const auto* text = run->properties().get_as<std::string>("text");
    ASTER_CHECK(text != nullptr && *text == "表头 & A");

    const auto* row1 = r.document.node(table->children()[1]);
    ASTER_CHECK(row1 != nullptr && row1->children().size() == 1);
    if (row1 == nullptr) return;
    const auto* merged = r.document.node(row1->children()[0]);
    ASTER_CHECK(merged != nullptr);
    if (merged == nullptr) return;
    const auto* colspan = merged->properties().get_as<std::string>("table:column-span");
    ASTER_CHECK(colspan != nullptr && *colspan == "2");
    const auto* rowspan = merged->properties().get_as<std::string>("table:row-merge");
    ASTER_CHECK(rowspan != nullptr && *rowspan == "restart");

    // 未知表格整段 Preserved，原始字节完整保留
    for (const auto& s : r.spans) {
        if (s.role != SpanRole::BodyElement || s.state != NodeState::Preserved) continue;
        const auto* node = r.document.node(s.node_id);
        ASTER_CHECK(node != nullptr && node->state() == NodeState::Preserved);
        if (node == nullptr) continue;
        const std::string_view payload = as_string(
            ByteView{node->preserved_payload().data(), node->preserved_payload().size()});
        ASTER_CHECK(payload.find("<w:tblPrEx>") != std::string_view::npos);
        ASTER_CHECK(payload.find("<w:t>nested</w:t>") != std::string_view::npos);
    }
}

void test_table_clean_roundtrip() {
    const auto zip = make_docx(kTableXml);
    const auto imported = import_docx(ByteView{zip.data(), zip.size()});
    ASTER_CHECK(imported.has_value());
    if (!imported) return;
    const auto exported = export_docx_clean(imported.value());
    ASTER_CHECK(exported.has_value());
    if (!exported) return;
    const auto out_pkg = default_opc_container().unpack(
        ByteView{exported.value().data(), exported.value().size()});
    ASTER_CHECK(out_pkg.has_value());
    if (!out_pkg) return;
    const auto& in_pkg = imported.value().package;
    ASTER_CHECK(in_pkg.part_count() == out_pkg.value().part_count());
    for (const auto* a : in_pkg.ordered_parts()) {
        const auto* b = out_pkg.value().part(a->name);
        ASTER_CHECK(b != nullptr && a->bytes == b->bytes);
    }
    ASTER_CHECK(out_pkg.value().verify_preserved(imported.value().bag));
}

void test_table_cell_local_edit() {
    const auto zip = make_docx(kTableXml);
    auto imported = import_docx(ByteView{zip.data(), zip.size()});
    ASTER_CHECK(imported.has_value());
    if (!imported) return;
    DocxEditor editor{std::move(imported.value())};

    // 文档顺序：0=before, 1/2=第一行两单元格, 3=合并单元格, 4=after
    for (std::size_t i = 0; i < 5; ++i) {
        ASTER_CHECK(editor.modelled_paragraph(i).has_value());
    }
    ASTER_CHECK(!editor.modelled_paragraph(5).has_value());

    const auto target = editor.modelled_paragraph(3);
    ASTER_CHECK(target.has_value());
    if (!target) return;
    const auto* para = editor.document().node(target.value());
    ASTER_CHECK(para != nullptr);
    if (para == nullptr) return;
    // 单元格内段落的父节点应为 TableCell
    const auto* cell = editor.document().node(para->parent());
    ASTER_CHECK(cell != nullptr && cell->kind() == NodeKind::TableCell);

    const auto set = editor.set_paragraph_text(
        target.value(), "A & <B> 中文 &amp; 编辑");
    ASTER_CHECK(set.has_value());
    ASTER_CHECK(editor.dirty_span_count() == 1);
    for (const auto& s : editor.result().spans) {
        if (s.patched_bytes.has_value()) {
            const auto* n = editor.document().node(s.node_id);
            ASTER_CHECK(n != nullptr && n->kind() == NodeKind::Table);
        }
    }

    const auto saved = editor.save();
    ASTER_CHECK(saved.has_value());
    if (!saved) return;
    const auto out_pkg = default_opc_container().unpack(
        ByteView{saved.value().data(), saved.value().size()});
    ASTER_CHECK(out_pkg.has_value());
    if (!out_pkg) return;
    const auto* out_doc = out_pkg.value().part("word/document.xml");
    ASTER_CHECK(out_doc != nullptr);
    if (!out_doc) return;
    const std::string_view out_xml = as_string(
        ByteView{out_doc->bytes.data(), out_doc->bytes.size()});
    ASTER_CHECK(out_xml.find("A &amp; &lt;B&gt; 中文 &amp;amp; 编辑") !=
                std::string_view::npos);
    ASTER_CHECK(out_xml.find("合并单元格 中文") == std::string_view::npos);
    // 表格结构、样式、合并属性、其他文本与其他部件全保留
    ASTER_CHECK(out_xml.find("<w:tblStyle w:val=\"TableGrid\"/>") != std::string_view::npos);
    ASTER_CHECK(out_xml.find("<w:gridSpan w:val=\"2\"/>") != std::string_view::npos);
    ASTER_CHECK(out_xml.find("<w:rPr><w:b/></w:rPr>") != std::string_view::npos);
    ASTER_CHECK(out_xml.find("<w:t>表头 &amp; A</w:t>") != std::string_view::npos);
    ASTER_CHECK(out_xml.find("<w:tblPrEx>") != std::string_view::npos);
    const auto* rels_before = editor.result().package.part("_rels/.rels");
    const auto* rels_after = out_pkg.value().part("_rels/.rels");
    ASTER_CHECK(rels_before != nullptr && rels_after != nullptr &&
                rels_before->bytes == rels_after->bytes);

    // 所有 span 按文档顺序原样出现在输出中（脏 span 用补丁字节）
    const auto& result = editor.result();
    std::size_t search_from = 0;
    for (const auto& s : result.spans) {
        const ByteBuffer expected = s.patched_bytes.has_value()
                                        ? *s.patched_bytes
                                        : ByteBuffer{result.original_document_xml.data() + s.begin,
                                                     result.original_document_xml.data() + s.end};
        const auto begin_it = out_doc->bytes.begin() +
                              static_cast<std::ptrdiff_t>(search_from);
        const auto it = std::search(begin_it, out_doc->bytes.end(),
                                    expected.begin(), expected.end());
        ASTER_CHECK(it != out_doc->bytes.end());
        if (it != out_doc->bytes.end()) {
            search_from = static_cast<std::size_t>(it - out_doc->bytes.begin()) +
                          expected.size();
        }
    }
    ASTER_CHECK(search_from == out_doc->bytes.size());

    // 重新导入后表格结构不变，编辑文本可读回
    auto reimported = import_docx(ByteView{saved.value().data(), saved.value().size()});
    ASTER_CHECK(reimported.has_value());
    if (!reimported) return;
    const auto& rr = reimported.value();
    ASTER_CHECK(rr.stats.modelled_tables == 1);
    ASTER_CHECK(rr.stats.modelled_rows == 2);
    ASTER_CHECK(rr.stats.modelled_cells == 3);
    ASTER_CHECK(rr.stats.preserved_elements == 1);
    ASTER_CHECK(rr.stats.dropped == 0);
    ASTER_CHECK(rr.stats.byte_coverage_complete());
    DocxEditor reeditor{std::move(reimported.value())};
    const auto p3 = reeditor.modelled_paragraph(3);
    ASTER_CHECK(p3.has_value());
    if (!p3) return;
    const auto* n = reeditor.document().node(p3.value());
    const auto* run = reeditor.document().node(n->children()[0]);
    const auto* text = run->properties().get_as<std::string>("text");
    ASTER_CHECK(text != nullptr && *text == "A & <B> 中文 &amp; 编辑");
}

void test_table_external_udm_run_insertion_is_patched() {
    const auto zip = make_docx(kTableXml);
    auto imported = import_docx(ByteView{zip.data(), zip.size()});
    ASTER_CHECK(imported.has_value());
    if (!imported) return;
    const auto* span = table_span(imported.value());
    ASTER_CHECK(span != nullptr);
    if (span == nullptr) return;
    const auto* table = imported.value().document.node(span->node_id);
    ASTER_CHECK(table != nullptr && table->children().size() == 2);
    if (table == nullptr) return;
    const auto* row = imported.value().document.node(table->children()[0]);
    ASTER_CHECK(row != nullptr && !row->children().empty());
    if (row == nullptr) return;
    const auto* cell = imported.value().document.node(row->children()[0]);
    ASTER_CHECK(cell != nullptr && !cell->children().empty());
    if (cell == nullptr) return;
    auto* para = imported.value().document.node(cell->children()[0]);
    ASTER_CHECK(para != nullptr);
    if (para == nullptr) return;

    const auto extra = imported.value().document.create_node(NodeKind::Run);
    ASTER_CHECK(extra.has_value());
    (void)imported.value().document.node(extra.value())->set_property(
        "text", std::string{" 单元格内新增"});
    (void)imported.value().document.append(para->id(), extra.value());

    DocxEditor editor{std::move(imported.value())};
    const auto p1 = editor.modelled_paragraph(1);
    ASTER_CHECK(p1.has_value());
    if (!p1) return;
    const auto* n = editor.document().node(p1.value());
    const auto res = editor.set_run_text(n->children()[0], "表头 & A 已改");
    ASTER_CHECK(res.has_value());
    ASTER_CHECK(editor.dirty_span_count() == 1);
    const auto saved = editor.save();
    ASTER_CHECK(saved.has_value());
    if (!saved) return;
    const auto reimported = import_docx(
        ByteView{saved.value().data(), saved.value().size()});
    ASTER_CHECK(reimported.has_value());
    if (reimported) {
        ASTER_CHECK(reimported.value().stats.modelled_runs == 6);  // 原 5 + 新增 1
        ASTER_CHECK(reimported.value().stats.modelled_tables == 1);
        ASTER_CHECK(reimported.value().stats.preserved_elements == 1);
        ASTER_CHECK(reimported.value().stats.dropped == 0);
        ASTER_CHECK(reimported.value().stats.package_coverage_complete());
    }
}

} // namespace

void register_docx_table_tests() {
    ASTER_CASE("docx 表格建模白名单与 UDM 树", test_table_modelled_tree);
    ASTER_CASE("docx 表格 clean 往返字节级等价", test_table_clean_roundtrip);
    ASTER_CASE("docx 表格单元格局部编辑", test_table_cell_local_edit);
    ASTER_CASE("docx 表格单元格外部新增 Run 的增量补丁", test_table_external_udm_run_insertion_is_patched);
}
