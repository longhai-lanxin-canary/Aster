#include "test_framework.hpp"

#include <aster/format/docx_exporter.hpp>
#include <aster/format/docx_importer.hpp>
#include <aster/format/opc_package.hpp>
#include <aster/format/xml_scanner.hpp>

#include <string>
#include <string_view>

namespace {

using aster::base::as_bytes;
using aster::base::as_string;
using aster::base::ByteView;
using aster::format::DocxImportResult;
using aster::format::OpcPackage;
using aster::format::OpcPart;
using aster::format::PreserveBag;
using aster::format::SpanRole;
using aster::format::default_opc_container;
using aster::format::decode_xml_text;
using aster::format::export_docx_clean;
using aster::format::import_docx;
using aster::format::import_document_xml;
using aster::format::scan_xml_elements;
using aster::format::xml_attribute;
using aster::format::xml_direct_children;
using aster::model::NodeKind;
using aster::model::NodeState;

constexpr std::string_view kSampleXml =
    "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\n"
    "<w:document xmlns:w=\"http://schemas.openxmlformats.org/wordprocessingml/2006/main\">"
    "<w:body>"
    "<w:p><w:pPr><w:pStyle w:val=\"Heading1\"/><w:jc w:val=\"center\"/></w:pPr>"
    "<w:r><w:rPr><w:b/><w:sz w:val=\"28\"/></w:rPr><w:t>Aster &amp; Office</w:t></w:r>"
    "<w:r><w:t xml:space=\"preserve\"> 全离线</w:t></w:r></w:p>"
    "<w:tbl><w:tr><w:tc><w:p><w:r><w:t>table</w:t></w:r></w:p></w:tc></w:tr></w:tbl>"
    "<w:p><w:r><w:fldChar w:fldCharType=\"begin\"/></w:r></w:p>"
    "<!-- trailing comment -->"
    "<w:sectPr><w:pgSz w:w=\"11906\" w:h=\"16838\"/></w:sectPr>"
    "</w:body></w:document>";

void test_xml_scanner_boundaries() {
    const std::string xml =
        "<?xml version=\"1.0\"?>\n"
        "<root a=\"a>b\" b='x/y'>\n"
        "  <!-- <fake> -->\n"
        "  <![CDATA[<not-a-tag>]]>\n"
        "  <self/>\n"
        "  <outer><inner>text</inner></outer>\n"
        "</root>";
    const auto scan = scan_xml_elements(as_bytes(xml));
    ASTER_CHECK(scan.has_value());
    if (!scan) return;
    ASTER_CHECK(scan.value().elements.size() == 4);
    const auto& root = scan.value().elements[0];
    ASTER_CHECK(root.name == "root" && root.depth == 0 && !root.self_closing);
    const auto children = xml_direct_children(scan.value(), root);
    ASTER_CHECK(children.size() == 2);
    ASTER_CHECK(children[0].name == "self" && children[0].self_closing);
    ASTER_CHECK(children[1].name == "outer" && children[1].depth == 1);
    ASTER_CHECK(xml_attribute(xml, root, "a") == "a>b");
    ASTER_CHECK(xml_attribute(xml, root, "b") == "x/y");
    ASTER_CHECK(!xml_attribute(xml, root, "missing").has_value());

    const auto inner = xml_direct_children(scan.value(), children[1]);
    ASTER_CHECK(inner.size() == 1 && inner[0].name == "inner" && inner[0].depth == 2);
    ASTER_CHECK(xml.substr(children[1].begin, children[1].end - children[1].begin) ==
                "<outer><inner>text</inner></outer>");

    ASTER_CHECK(decode_xml_text("A &amp; B &lt;C&gt; &#x4E2D; &#25991;") == "A & B <C> 中 文");
    ASTER_CHECK(decode_xml_text("&unknown;") == "&unknown;");
}

void test_xml_scanner_rejects_malformed() {
    ASTER_CHECK(!scan_xml_elements(as_bytes("<a><b></a>")).has_value());
    ASTER_CHECK(!scan_xml_elements(as_bytes("<a>")).has_value());
    ASTER_CHECK(!scan_xml_elements(as_bytes("<a><!-- unterminated")).has_value());
    ASTER_CHECK(!scan_xml_elements(as_bytes("</a>")).has_value());
}

void test_import_modelled_and_preserved() {
    const auto imported = import_document_xml(as_bytes(kSampleXml));
    ASTER_CHECK(imported.has_value());
    if (!imported) return;

    const auto& r = imported.value();
    ASTER_CHECK(r.stats.modelled_paragraphs == 2);  // 1 个正文段落 + 1 个表格单元格段落
    ASTER_CHECK(r.stats.modelled_runs == 3);
    ASTER_CHECK(r.stats.modelled_tables == 1);
    ASTER_CHECK(r.stats.modelled_rows == 1);
    ASTER_CHECK(r.stats.modelled_cells == 1);
    ASTER_CHECK(r.stats.modelled_sections == 1);
    ASTER_CHECK(r.stats.preserved_elements == 1);  // 字段段落；w:sectPr 已建模
    ASTER_CHECK(r.stats.dropped == 0);
    ASTER_CHECK(r.stats.byte_coverage_complete());
    ASTER_CHECK(r.stats.covered_bytes == kSampleXml.size());
    ASTER_CHECK(r.stats.span_count >= 5);
    ASTER_CHECK(r.bag.verify_integrity());
    ASTER_CHECK(r.bag.entry_count() == r.stats.span_count);

    // 重建 document.xml 与原文字节完全一致
    const auto rebuilt = r.rebuild_document_xml();
    ASTER_CHECK(rebuilt.has_value());
    if (rebuilt) {
        ASTER_CHECK(rebuilt.value() == r.original_document_xml);
    }

    // 检查段落文本与样式属性（含实体解码与东亚文字）
    std::size_t runs_found = 0;
    std::string combined;
    for (const auto& span : r.spans) {
        if (span.role != SpanRole::BodyElement || span.state != NodeState::Modelled) continue;
        const auto* node = r.document.node(span.node_id);
        ASTER_CHECK(node != nullptr);
        if (node == nullptr) continue;
        if (node->kind() == NodeKind::Table) {
            ASTER_CHECK(node->children().size() == 1);
            continue;
        }
        if (node->kind() == NodeKind::Section) {
            const auto* width = node->properties().get_as<std::string>("fo:page-width");
            ASTER_CHECK(width != nullptr && *width == "11906");
            continue;
        }
        ASTER_CHECK(node->kind() == NodeKind::Paragraph);
        const auto* style = node->properties().get_as<std::string>("style:id");
        ASTER_CHECK(style != nullptr && *style == "Heading1");
        const auto* align = node->properties().get_as<std::string>("fo:text-align");
        ASTER_CHECK(align != nullptr && *align == "center");
        for (const auto rid : node->children()) {
            const auto* run = r.document.node(rid);
            ASTER_CHECK(run != nullptr && run->kind() == NodeKind::Run);
            if (const auto* text = run->properties().get_as<std::string>("text")) {
                combined += *text;
                ++runs_found;
            }
        }
    }
    ASTER_CHECK(runs_found == 2);
    ASTER_CHECK(combined == "Aster & Office 全离线");

    // Preserved 节点携带原始字节
    std::size_t preserved_with_payload = 0;
    for (const auto& span : r.spans) {
        if (span.role != SpanRole::BodyElement || span.state != NodeState::Preserved) continue;
        const auto* node = r.document.node(span.node_id);
        ASTER_CHECK(node != nullptr && node->state() == NodeState::Preserved);
        if (node && !node->preserved_payload().empty()) {
            ++preserved_with_payload;
        }
    }
    ASTER_CHECK(preserved_with_payload == 1);
}

void test_docx_clean_roundtrip() {
    OpcPackage pkg;
    OpcPart doc;
    doc.name = "word/document.xml";
    const auto sample_view = as_bytes(kSampleXml);
    doc.bytes.assign(sample_view.begin(), sample_view.end());
    doc.compression_method = 8;
    ASTER_CHECK(pkg.add_part(doc).has_value());

    OpcPart rels;
    rels.name = "_rels/.rels";
    const std::string rels_xml = "<?xml version=\"1.0\"?><Relationships/>";
    const auto rels_view = as_bytes(rels_xml);
    rels.bytes.assign(rels_view.begin(), rels_view.end());
    rels.compression_method = 8;
    ASTER_CHECK(pkg.add_part(rels).has_value());

    const auto zip = default_opc_container().pack(pkg);
    ASTER_CHECK(zip.has_value());
    if (!zip) return;

    const auto imported = import_docx(ByteView{zip.value().data(), zip.value().size()});
    ASTER_CHECK(imported.has_value());
    if (!imported) return;

    const auto& r = imported.value();
    ASTER_CHECK(r.package.verify_preserved(r.bag));
    ASTER_CHECK(r.stats.dropped == 0);

    const auto exported = export_docx_clean(r);
    ASTER_CHECK(exported.has_value());
    if (!exported) return;

    const auto unpacked = default_opc_container().unpack(
        ByteView{exported.value().data(), exported.value().size()});
    ASTER_CHECK(unpacked.has_value());
    if (!unpacked) return;

    ASTER_CHECK(unpacked.value().part_count() == pkg.part_count());
    const auto* before = pkg.part("word/document.xml");
    const auto* after = unpacked.value().part("word/document.xml");
    ASTER_CHECK(before != nullptr && after != nullptr);
    ASTER_CHECK(before != nullptr && after != nullptr && before->bytes == after->bytes);
    ASTER_CHECK(unpacked.value().verify_preserved(r.bag));
}

void test_import_rejects_non_docx() {
    const std::string plain = "not a zip archive";
    ASTER_CHECK(!import_docx(as_bytes(plain)).has_value());
}

} // namespace

void register_docx_import_tests() {
    ASTER_CASE("XML 扫描器边界与属性", test_xml_scanner_boundaries);
    ASTER_CASE("XML 扫描器拒绝损坏输入", test_xml_scanner_rejects_malformed);
    ASTER_CASE("docx 保守建模与 Preserve Bag", test_import_modelled_and_preserved);
    ASTER_CASE("docx clean 往返字节级等价", test_docx_clean_roundtrip);
    ASTER_CASE("docx 导入拒绝非 OPC 输入", test_import_rejects_non_docx);
}
