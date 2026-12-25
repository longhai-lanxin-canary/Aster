#include "test_framework.hpp"

#include <aster/format/docx_editor.hpp>
#include <aster/format/docx_importer.hpp>
#include <aster/format/opc_package.hpp>
#include <aster/format/xml_scanner.hpp>

#include <algorithm>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

using aster::base::as_bytes;
using aster::base::ByteBuffer;
using aster::base::ByteView;
using aster::base::ErrorCode;
using aster::base::NodeId;
using aster::format::DocxEditor;
using aster::format::OpcPackage;
using aster::format::OpcPart;
using aster::format::SpanRole;
using aster::format::default_opc_container;
using aster::format::encode_xml_text;
using aster::format::import_docx;
using aster::model::NodeKind;
using aster::model::NodeState;

constexpr std::string_view kEditableXml =
    "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\n"
    "<w:document xmlns:w=\"http://schemas.openxmlformats.org/wordprocessingml/2006/main\">"
    "<w:body>"
    "<w:p><w:pPr><w:pStyle w:val=\"Title\"/></w:pPr>"
    "<w:r><w:rPr><w:b/><w:sz w:val=\"28\"/></w:rPr><w:t>Hello &amp; World</w:t></w:r>"
    "<w:r><w:t xml:space=\"preserve\"> tail</w:t></w:r></w:p>"
    "<w:tbl><w:tr><w:tc><w:p><w:r><w:t>table</w:t></w:r></w:p></w:tc></w:tr></w:tbl>"
    "<w:p><w:r><w:fldChar w:fldCharType=\"begin\"/></w:r></w:p>"
    "<w:sectPr><w:pgSz w:w=\"11906\"/></w:sectPr>"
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

void test_encode_xml_text() {
    ASTER_CHECK(encode_xml_text("A & B <C> \"D\" 中文") ==
                "A &amp; B &lt;C&gt; \"D\" 中文");
}

void test_local_text_patch() {
    const auto zip = make_docx(kEditableXml);
    auto imported = import_docx(ByteView{zip.data(), zip.size()});
    ASTER_CHECK(imported.has_value());
    if (!imported) return;

    DocxEditor editor{std::move(imported.value())};
    ASTER_CHECK(editor.is_clean());
    ASTER_CHECK(editor.dirty_span_count() == 0);
    const auto& result = editor.result();

    const auto para0 = editor.modelled_paragraph(0);
    ASTER_CHECK(para0.has_value());
    if (!para0) return;
    const auto* para_node = editor.document().node(para0.value());
    ASTER_CHECK(para_node != nullptr);
    ASTER_CHECK(para_node->children().size() == 2);

    const auto set = editor.set_run_text(para_node->children()[0], "Aster & <Office> 已编辑");
    ASTER_CHECK(set.has_value());
    ASTER_CHECK(!editor.is_clean());
    ASTER_CHECK(editor.dirty_span_count() == 1);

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
    const std::string_view out_xml = aster::base::as_string(
        ByteView{out_doc->bytes.data(), out_doc->bytes.size()});

    // 仅目标 <w:t> 文本变化，w:rPr、样式、xml:space、表格、字段、节属性字节全保留
    ASTER_CHECK(out_xml.find("Aster &amp; &lt;Office&gt; 已编辑") != std::string_view::npos);
    ASTER_CHECK(out_xml.find("<w:rPr><w:b/><w:sz w:val=\"28\"/></w:rPr>") !=
                std::string_view::npos);
    ASTER_CHECK(out_xml.find("<w:pStyle w:val=\"Title\"/>") != std::string_view::npos);
    ASTER_CHECK(out_xml.find("<w:t xml:space=\"preserve\"> tail</w:t>") !=
                std::string_view::npos);
    ASTER_CHECK(out_xml.find("<w:tbl>") != std::string_view::npos);
    ASTER_CHECK(out_xml.find("<w:fldChar w:fldCharType=\"begin\"/>") !=
                std::string_view::npos);
    ASTER_CHECK(out_xml.find("<w:sectPr>") != std::string_view::npos);

    // 所有 span（脏 span 使用补丁后字节）按顺序原样出现在输出 document.xml 中
    std::size_t search_from = 0;
    std::size_t dirty_seen = 0;
    for (const auto& s : result.spans) {
        const ByteBuffer expected = s.patched_bytes.has_value()
                                        ? *s.patched_bytes
                                        : ByteBuffer{result.original_document_xml.data() + s.begin,
                                                     result.original_document_xml.data() + s.end};
        if (s.patched_bytes.has_value()) {
            ++dirty_seen;
        }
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
    ASTER_CHECK(dirty_seen == 1);
    ASTER_CHECK(search_from == out_doc->bytes.size());

    // 其余 OPC 部件字节级等价
    const auto* rels_before = result.package.part("_rels/.rels");
    const auto* rels_after = out_pkg.value().part("_rels/.rels");
    ASTER_CHECK(rels_before != nullptr && rels_after != nullptr &&
                rels_before->bytes == rels_after->bytes);

    // 重新导入后仍然是 0 Dropped、100% 覆盖，且文本可读回
    auto reimported = import_docx(
        ByteView{saved.value().data(), saved.value().size()});
    ASTER_CHECK(reimported.has_value());
    if (reimported) {
        ASTER_CHECK(reimported.value().stats.dropped == 0);
        ASTER_CHECK(reimported.value().stats.byte_coverage_complete());
        ASTER_CHECK(reimported.value().stats.modelled_paragraphs ==
                    result.stats.modelled_paragraphs);
        ASTER_CHECK(reimported.value().stats.preserved_elements ==
                    result.stats.preserved_elements);
        DocxEditor reeditor{std::move(reimported.value())};
        const auto p0 = reeditor.modelled_paragraph(0);
        ASTER_CHECK(p0.has_value());
        if (p0) {
            const auto* n = reeditor.document().node(p0.value());
            const auto* run = reeditor.document().node(n->children()[0]);
            const auto* text = run->properties().get_as<std::string>("text");
            ASTER_CHECK(text != nullptr && *text == "Aster & <Office> 已编辑");
        }
    }
}

void test_preserved_edit_rejected() {
    const auto zip = make_docx(kEditableXml);
    auto imported = import_docx(ByteView{zip.data(), zip.size()});
    ASTER_CHECK(imported.has_value());
    if (!imported) return;

    std::vector<NodeId> preserved_runs;
    for (const auto& span : imported.value().spans) {
        if (span.role != SpanRole::BodyElement || span.state != NodeState::Preserved) continue;
        const auto* node = imported.value().document.node(span.node_id);
        ASTER_CHECK(node != nullptr && node->state() == NodeState::Preserved);
        const auto run = imported.value().document.create_node(NodeKind::Run);
        ASTER_CHECK(run.has_value());
        if (run) {
            (void)imported.value().document.append(node->id(), run.value());
            preserved_runs.push_back(run.value());
        }
    }
    ASTER_CHECK(preserved_runs.size() == 1);  // 仅字段段落；w:tbl 与 w:sectPr 已建模

    DocxEditor editor{std::move(imported.value())};
    for (const auto rid : preserved_runs) {
        const auto res = editor.set_run_text(rid, "should fail");
        ASTER_CHECK(!res.has_value());
        ASTER_CHECK(res.error().code == ErrorCode::PreservedOnly);
    }
    ASTER_CHECK(editor.is_clean());
}

void test_external_udm_run_insertion_is_patched() {
    const auto zip = make_docx(kEditableXml);
    auto imported = import_docx(ByteView{zip.data(), zip.size()});
    ASTER_CHECK(imported.has_value());
    if (!imported) return;

    // 外部直接向 UDM 追加一个无锚点属性的 Run，再调用 set_run_text；
    // 补丁引擎应保留原 Run 并将新 Run 作为最小插入补丁写出
    const aster::format::DocumentSpan* first_modelled = nullptr;
    for (const auto& s : imported.value().spans) {
        if (s.role == SpanRole::BodyElement && s.state == NodeState::Modelled) {
            first_modelled = &s;
            break;
        }
    }
    ASTER_CHECK(first_modelled != nullptr);
    if (first_modelled == nullptr) return;
    auto* p0 = imported.value().document.node(first_modelled->node_id);
    ASTER_CHECK(p0 != nullptr && p0->kind() == NodeKind::Paragraph);
    const auto extra = imported.value().document.create_node(NodeKind::Run);
    ASTER_CHECK(extra.has_value());
    (void)imported.value().document.node(extra.value())->set_property(
        "text", std::string{" 外部新增"});
    (void)imported.value().document.append(p0->id(), extra.value());

    DocxEditor editor{std::move(imported.value())};
    const auto para0 = editor.modelled_paragraph(0);
    ASTER_CHECK(para0.has_value());
    if (!para0) return;
    const auto* node = editor.document().node(para0.value());
    ASTER_CHECK(node->children().size() == 3);
    const auto res = editor.set_run_text(node->children()[0], "Hello & Aster");
    ASTER_CHECK(res.has_value());
    ASTER_CHECK(!editor.is_clean());
    const auto saved = editor.save();
    ASTER_CHECK(saved.has_value());
    if (!saved) return;
    const auto reimported = import_docx(
        ByteView{saved.value().data(), saved.value().size()});
    ASTER_CHECK(reimported.has_value());
    if (reimported) {
        ASTER_CHECK(reimported.value().stats.modelled_runs == 4);  // 原 3 + 新增 1
        ASTER_CHECK(reimported.value().stats.dropped == 0);
        ASTER_CHECK(reimported.value().stats.byte_coverage_complete());
    }
}

} // namespace

void register_docx_edit_tests() {
    ASTER_CASE("XML 文本编码", test_encode_xml_text);
    ASTER_CASE("docx 局部文本补丁与增量写回", test_local_text_patch);
    ASTER_CASE("docx 拒绝编辑 Preserved 节点", test_preserved_edit_rejected);
    ASTER_CASE("docx 外部 UDM 新增 Run 的增量补丁", test_external_udm_run_insertion_is_patched);
}
