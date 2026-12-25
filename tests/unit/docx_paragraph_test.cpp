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
using aster::format::SpanRole;
using aster::format::default_opc_container;
using aster::format::import_docx;

constexpr std::string_view kDocXml =
    "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\n"
    "<w:document xmlns:w=\"http://schemas.openxmlformats.org/wordprocessingml/2006/main\" "
    "xmlns:r=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships\">"
    "<w:body>"
    "<w:p><w:pPr><w:pStyle w:val=\"Title\"/></w:pPr><w:r><w:t>First</w:t></w:r></w:p>"
    "<w:p><w:r><w:t>Second</w:t></w:r></w:p>"
    "<w:tbl><w:tr><w:tc><w:p><w:r><w:t>Cell</w:t></w:r></w:p></w:tc></w:tr></w:tbl>"
    "<w:p><w:r><w:fldChar w:fldCharType=\"begin\"/></w:r></w:p>"
    "<w:sectPr><w:headerReference w:type=\"default\" r:id=\"rId2\"/>"
    "<w:pgSz w:w=\"11906\" w:h=\"16838\"/></w:sectPr>"
    "</w:body></w:document>";

constexpr std::string_view kHeaderXml =
    "<?xml version=\"1.0\" encoding=\"UTF-8\"?>"
    "<w:hdr xmlns:w=\"http://schemas.openxmlformats.org/wordprocessingml/2006/main\">"
    "<w:p><w:r><w:t>Aster header</w:t></w:r></w:p></w:hdr>";

constexpr std::string_view kDocRelsXml =
    "<?xml version=\"1.0\"?>"
    "<Relationships xmlns=\"http://schemas.openxmlformats.org/package/2006/relationships\">"
    "<Relationship Id=\"rId2\" Type=\"urn:header\" Target=\"header1.xml\"/></Relationships>";

void add_part(OpcPackage& pkg, std::string_view name, std::string_view content) {
    OpcPart part;
    part.name = std::string(name);
    const auto v = as_bytes(content);
    part.bytes.assign(v.begin(), v.end());
    part.compression_method = 8;
    (void)pkg.add_part(std::move(part));
}

ByteBuffer make_docx(bool with_header = false) {
    OpcPackage pkg;
    add_part(pkg, "[Content_Types].xml", "<Types/>");
    add_part(pkg, "_rels/.rels", "<Relationships/>");
    add_part(pkg, "word/document.xml", kDocXml);
    if (with_header) {
        add_part(pkg, "word/_rels/document.xml.rels", kDocRelsXml);
        add_part(pkg, "word/header1.xml", kHeaderXml);
    }
    return default_opc_container().pack(pkg).value();
}

std::string part_xml(const ByteBuffer& zip, std::string_view part) {
    const auto pkg = default_opc_container().unpack(ByteView{zip.data(), zip.size()});
    if (!pkg) return {};
    const auto* p = pkg.value().part(part);
    return p == nullptr ? std::string{}
                        : std::string{as_string(ByteView{p->bytes.data(), p->bytes.size()})};
}

std::size_t synthetic_spans(const DocxEditor& editor) {
    std::size_t n = 0;
    for (const auto& s : editor.result().spans) {
        if (s.synthetic) ++n;
    }
    return n;
}

void test_insert_paragraph() {
    const auto zip = make_docx();
    auto imported = import_docx(ByteView{zip.data(), zip.size()});
    ASTER_CHECK(imported.has_value());
    if (!imported) return;
    DocxEditor editor{std::move(imported.value())};
    const std::size_t spans_before = editor.result().spans.size();
    const std::size_t paras_before = editor.result().stats.modelled_paragraphs;

    const auto added = editor.insert_paragraph(0, "Inserted & <paragraph>");
    ASTER_CHECK(added.has_value());
    if (!added) return;
    ASTER_CHECK(synthetic_spans(editor) == 1);
    ASTER_CHECK(editor.result().spans.size() == spans_before + 1);
    ASTER_CHECK(editor.result().stats.span_count == spans_before + 1);
    ASTER_CHECK(editor.result().stats.modelled_paragraphs == paras_before + 1);
    ASTER_CHECK(editor.dirty_span_count() == 1);
    const auto new_para = editor.modelled_paragraph(0);
    ASTER_CHECK(new_para.has_value() && new_para.value() == added.value());
    const auto new_run = editor.run_at(added.value(), 0);
    ASTER_CHECK(new_run.has_value());
    if (new_run) {
        const auto* text = editor.document().node(new_run.value())
                               ->properties().get_as<std::string>("text");
        ASTER_CHECK(text != nullptr && *text == "Inserted & <paragraph>");
    }
    // 合成 span 是零长锚点，且全部字节来自 patched_bytes
    for (const auto& s : editor.result().spans) {
        if (!s.synthetic) continue;
        ASTER_CHECK(s.begin == s.end);
        ASTER_CHECK(s.role == SpanRole::BodyElement);
        ASTER_CHECK(s.patched_bytes.has_value());
        ASTER_CHECK(s.part_name == "word/document.xml");
    }

    const auto saved = editor.save();
    ASTER_CHECK(saved.has_value());
    if (!saved) return;
    const auto xml = part_xml(saved.value(), "word/document.xml");
    ASTER_CHECK(xml.find("<w:p><w:r><w:t>Inserted &amp; &lt;paragraph&gt;</w:t></w:r></w:p>") !=
                std::string::npos);
    ASTER_CHECK(xml.find("<w:pPr><w:pStyle w:val=\"Title\"/></w:pPr>") != std::string::npos);
    ASTER_CHECK(xml.find("<w:fldChar w:fldCharType=\"begin\"/>") != std::string::npos);
    const auto reimported = import_docx(ByteView{saved.value().data(), saved.value().size()});
    ASTER_CHECK(reimported.has_value());
    if (reimported) {
        ASTER_CHECK(reimported.value().stats.modelled_paragraphs == paras_before + 1);
        ASTER_CHECK(reimported.value().stats.dropped == 0);
        ASTER_CHECK(reimported.value().stats.package_coverage_complete());
        ASTER_CHECK(reimported.value().package.verify_preserved(reimported.value().bag));
    }
}

void test_erase_paragraph() {
    const auto zip = make_docx();
    auto imported = import_docx(ByteView{zip.data(), zip.size()});
    ASTER_CHECK(imported.has_value());
    if (!imported) return;
    DocxEditor editor{std::move(imported.value())};
    const auto target = editor.modelled_paragraph(1);
    ASTER_CHECK(target.has_value());
    if (!target) return;
    const std::size_t spans_before = editor.result().spans.size();
    ASTER_CHECK(editor.erase_paragraph(target.value()).has_value());
    ASTER_CHECK(editor.document().node(target.value()) == nullptr);
    ASTER_CHECK(editor.result().spans.size() == spans_before);  // 空补丁，不删 span
    ASTER_CHECK(editor.dirty_span_count() == 1);
    for (const auto& s : editor.result().spans) {
        if (s.node_id == target.value()) {
            ASTER_CHECK(s.patched_bytes.has_value() && s.patched_bytes->empty());
        }
    }
    const auto saved = editor.save();
    ASTER_CHECK(saved.has_value());
    if (!saved) return;
    const auto xml = part_xml(saved.value(), "word/document.xml");
    ASTER_CHECK(xml.find("<w:t>Second</w:t>") == std::string::npos);
    ASTER_CHECK(xml.find("<w:t>First</w:t>") != std::string::npos);
    ASTER_CHECK(xml.find("<w:t>Cell</w:t>") != std::string::npos);
    ASTER_CHECK(xml.find("<w:pgSz w:w=\"11906\" w:h=\"16838\"/>") != std::string::npos);
    const auto reimported = import_docx(ByteView{saved.value().data(), saved.value().size()});
    ASTER_CHECK(reimported.has_value());
    if (reimported) {
        ASTER_CHECK(reimported.value().stats.modelled_paragraphs == 2);
        ASTER_CHECK(reimported.value().stats.dropped == 0);
        ASTER_CHECK(reimported.value().stats.package_coverage_complete());
    }
}

void test_edit_and_remove_inserted_paragraph() {
    const auto zip = make_docx();
    auto imported = import_docx(ByteView{zip.data(), zip.size()});
    ASTER_CHECK(imported.has_value());
    if (!imported) return;
    DocxEditor editor{std::move(imported.value())};
    const auto original_xml = editor.result().original_document_xml;
    const std::size_t spans_before = editor.result().spans.size();
    const auto added = editor.insert_paragraph(1, "Original inserted");
    ASTER_CHECK(added.has_value());
    if (!added) return;
    const auto run = editor.run_at(added.value(), 0);
    ASTER_CHECK(run.has_value());
    if (!run) return;
    ASTER_CHECK(editor.set_run_text(run.value(), "Edited & <inserted>").has_value());
    ASTER_CHECK(editor.set_run_property(run.value(), "fo:b",
                                        aster::model::PropertyValue{true}).has_value());
    const auto saved = editor.save();
    ASTER_CHECK(saved.has_value());
    if (!saved) return;
    const auto xml = part_xml(saved.value(), "word/document.xml");
    ASTER_CHECK(xml.find("<w:t>Edited &amp; &lt;inserted&gt;</w:t>") != std::string::npos);
    ASTER_CHECK(xml.find("<w:b/>") != std::string::npos);

    // 删除合成段落应把文档恢复到与原文等价（仅可能保留已删除段落的空补丁差异）
    ASTER_CHECK(editor.erase_paragraph(added.value()).has_value());
    ASTER_CHECK(synthetic_spans(editor) == 0);
    ASTER_CHECK(editor.result().spans.size() == spans_before);
    const auto restored = editor.save();
    ASTER_CHECK(restored.has_value());
    if (restored) {
        ASTER_CHECK(part_xml(restored.value(), "word/document.xml") ==
                    std::string{as_string(ByteView{original_xml.data(), original_xml.size()})});
    }
}

void test_insert_paragraph_in_header_part() {
    const auto zip = make_docx(true);
    auto imported = import_docx(ByteView{zip.data(), zip.size()});
    ASTER_CHECK(imported.has_value());
    if (!imported) return;
    DocxEditor editor{std::move(imported.value())};
    // Modelled 段落顺序：0/1 正文、2 表格单元格、3 页眉
    const auto header_para = editor.modelled_paragraph(3);
    ASTER_CHECK(header_para.has_value());
    if (!header_para) return;
    const auto added = editor.insert_paragraph(3, "New header paragraph");
    ASTER_CHECK(added.has_value());
    std::size_t synthetic_in_header = 0;
    for (const auto& s : editor.result().spans) {
        if (s.synthetic && s.part_name == "word/header1.xml") ++synthetic_in_header;
    }
    ASTER_CHECK(synthetic_in_header == 1);
    const auto saved = editor.save();
    ASTER_CHECK(saved.has_value());
    if (!saved) return;
    const auto hdr = part_xml(saved.value(), "word/header1.xml");
    ASTER_CHECK(hdr.find("<w:t>New header paragraph</w:t>") != std::string::npos);
    ASTER_CHECK(part_xml(saved.value(), "word/document.xml") ==
                std::string{as_string(ByteView{
                    editor.result().original_document_xml.data(),
                    editor.result().original_document_xml.size()})});
    const auto reimported = import_docx(ByteView{saved.value().data(), saved.value().size()});
    ASTER_CHECK(reimported.has_value());
    if (reimported) {
        ASTER_CHECK(reimported.value().stats.package_coverage_complete());
        ASTER_CHECK(reimported.value().stats.modelled_parts == 2);
    }
}

void test_paragraph_edit_rejections() {
    const auto zip = make_docx();
    auto imported = import_docx(ByteView{zip.data(), zip.size()});
    ASTER_CHECK(imported.has_value());
    if (!imported) return;
    DocxEditor editor{std::move(imported.value())};
    ASTER_CHECK(!editor.insert_paragraph(99, "x").has_value());
    // 表格单元格内段落不是顶层元素，段落级编辑必须拒绝而非破坏 XML
    const auto cell_para = editor.modelled_paragraph(2);
    ASTER_CHECK(cell_para.has_value());
    if (!cell_para) return;
    const auto bad_erase = editor.erase_paragraph(cell_para.value());
    ASTER_CHECK(!bad_erase.has_value());
    ASTER_CHECK(bad_erase.error().code == ErrorCode::UnsupportedFormat);
    ASTER_CHECK(editor.is_clean());
    ASTER_CHECK(editor.document().node(cell_para.value()) != nullptr);
}

} // namespace

void register_docx_paragraph_tests() {
    ASTER_CASE("docx 插入顶层段落（合成 span）", test_insert_paragraph);
    ASTER_CASE("docx 删除顶层段落（空补丁）", test_erase_paragraph);
    ASTER_CASE("docx 编辑并移除合成段落", test_edit_and_remove_inserted_paragraph);
    ASTER_CASE("docx 页眉部件插入段落", test_insert_paragraph_in_header_part);
    ASTER_CASE("docx 段落级编辑的拒绝边界", test_paragraph_edit_rejections);
}
