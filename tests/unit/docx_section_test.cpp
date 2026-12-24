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
using aster::format::DocxEditor;
using aster::format::OpcPackage;
using aster::format::OpcPart;
using aster::format::PreserveBag;
using aster::format::SpanRole;
using aster::format::default_opc_container;
using aster::format::export_docx_clean;
using aster::format::import_docx;
using aster::model::NodeKind;
using aster::model::NodeState;

constexpr std::string_view kSectionXml =
    "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\n"
    "<w:document xmlns:w=\"http://schemas.openxmlformats.org/wordprocessingml/2006/main\" "
    "xmlns:r=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships\">"
    "<w:body>"
    "<w:p><w:r><w:t>正文段落</w:t></w:r></w:p>"
    "<w:sectPr>"
    "<w:headerReference w:type=\"default\" r:id=\"rId2\"/>"
    "<w:footerReference w:type=\"default\" r:id=\"rId3\"/>"
    "<w:type w:val=\"nextPage\"/>"
    "<w:pgSz w:w=\"11906\" w:h=\"16838\" w:orient=\"portrait\"/>"
    "<w:pgMar w:top=\"1440\" w:right=\"1800\" w:bottom=\"1440\" w:left=\"1800\" "
    "w:header=\"720\" w:footer=\"720\" w:gutter=\"0\"/>"
    "<w:pgNumType w:fmt=\"decimal\"/>"
    "<w:cols w:num=\"2\" w:space=\"425\"/>"
    "<w:docGrid w:linePitch=\"312\"/>"
    "</w:sectPr>"
    "</w:body></w:document>";

constexpr std::string_view kUnknownSectionXml =
    "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
    "<w:document xmlns:w=\"http://schemas.openxmlformats.org/wordprocessingml/2006/main\">"
    "<w:body><w:p><w:r><w:t>正文</w:t></w:r></w:p>"
    "<w:sectPr><w:pgSz w:w=\"11906\"/><w:pgBorders><w:top w:val=\"single\"/></w:pgBorders>"
    "</w:sectPr></w:body></w:document>";

constexpr std::string_view kRelsXml =
    "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>"
    "<Relationships xmlns=\"http://schemas.openxmlformats.org/package/2006/relationships\">"
    "<Relationship Id=\"rId1\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/officeDocument\" Target=\"word/document.xml\"/>"
    "</Relationships>";

constexpr std::string_view kDocumentRelsXml =
    "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>"
    "<Relationships xmlns=\"http://schemas.openxmlformats.org/package/2006/relationships\">"
    "<Relationship Id=\"rId2\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/header\" Target=\"header1.xml\"/>"
    "<Relationship Id=\"rId3\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/footer\" Target=\"footer1.xml\"/>"
    "</Relationships>";

constexpr std::string_view kHeaderXml =
    "<?xml version=\"1.0\"?><w:hdr xmlns:w=\"http://schemas.openxmlformats.org/wordprocessingml/2006/main\">"
    "<w:p><w:r><w:t>页眉 &amp; 内容</w:t></w:r></w:p></w:hdr>";

constexpr std::string_view kFooterXml =
    "<?xml version=\"1.0\"?><w:ftr xmlns:w=\"http://schemas.openxmlformats.org/wordprocessingml/2006/main\">"
    "<w:p><w:r><w:t>页脚内容</w:t></w:r></w:p></w:ftr>";

constexpr std::string_view kContentTypesXml =
    "<?xml version=\"1.0\"?><Types xmlns=\"http://schemas.openxmlformats.org/package/2006/content-types\">"
    "<Default Extension=\"xml\" ContentType=\"application/xml\"/></Types>";

void add_part(OpcPackage& pkg, std::string_view name, std::string_view content) {
    OpcPart part;
    part.name = std::string(name);
    const auto v = as_bytes(content);
    part.bytes.assign(v.begin(), v.end());
    part.compression_method = 8;
    (void)pkg.add_part(std::move(part));
}

ByteBuffer make_docx(std::string_view doc_xml) {
    OpcPackage pkg;
    add_part(pkg, "[Content_Types].xml", kContentTypesXml);
    add_part(pkg, "_rels/.rels", kRelsXml);
    add_part(pkg, "word/document.xml", doc_xml);
    add_part(pkg, "word/_rels/document.xml.rels", kDocumentRelsXml);
    add_part(pkg, "word/header1.xml", kHeaderXml);
    add_part(pkg, "word/footer1.xml", kFooterXml);
    return default_opc_container().pack(pkg).value();
}

const aster::format::DocumentSpan* section_span(const aster::format::DocxImportResult& r) {
    for (const auto& s : r.spans) {
        if (s.role != SpanRole::BodyElement || s.state != NodeState::Modelled) continue;
        const auto* n = r.document.node(s.node_id);
        if (n != nullptr && n->kind() == NodeKind::Section) return &s;
    }
    return nullptr;
}

bool has_part(const std::vector<std::string>& parts, std::string_view name) {
    return std::find(parts.begin(), parts.end(), name) != parts.end();
}

void test_section_modelled_and_package_coverage() {
    const auto zip = make_docx(kSectionXml);
    const auto imported = import_docx(ByteView{zip.data(), zip.size()});
    ASTER_CHECK(imported.has_value());
    if (!imported) return;
    const auto& r = imported.value();

    ASTER_CHECK(r.stats.modelled_sections == 1);
    ASTER_CHECK(r.stats.modelled_paragraphs == 3);  // document.xml + header1 + footer1
    ASTER_CHECK(r.stats.preserved_elements == 0);
    ASTER_CHECK(r.stats.dropped == 0);
    ASTER_CHECK(r.stats.byte_coverage_complete());
    ASTER_CHECK(r.stats.package_coverage_complete());
    ASTER_CHECK(r.bag.verify_integrity());
    ASTER_CHECK(r.package.verify_preserved(r.bag));
    ASTER_CHECK(r.bag.entry_count() == r.stats.span_count + r.opaque_parts.size());
    const auto rebuilt = r.rebuild_document_xml();
    ASTER_CHECK(rebuilt.has_value() && rebuilt.value() == r.original_document_xml);

    // 整包覆盖：3 个建模部件由各自 span 覆盖，其余 3 个部件整部件登记
    ASTER_CHECK(r.stats.modelled_parts == 3);
    ASTER_CHECK(has_part(r.modelled_parts, "word/document.xml"));
    ASTER_CHECK(has_part(r.modelled_parts, "word/header1.xml"));
    ASTER_CHECK(has_part(r.modelled_parts, "word/footer1.xml"));
    ASTER_CHECK(r.opaque_parts.size() == 3);
    ASTER_CHECK(r.stats.opaque_parts == 3);
    ASTER_CHECK(!has_part(r.opaque_parts, "word/header1.xml"));
    ASTER_CHECK(!has_part(r.opaque_parts, "word/footer1.xml"));
    ASTER_CHECK(has_part(r.opaque_parts, "word/_rels/document.xml.rels"));
    ASTER_CHECK(!has_part(r.opaque_parts, "word/document.xml"));
    ASTER_CHECK(r.stats.covered_bytes + r.stats.covered_part_bytes +
                r.stats.opaque_part_bytes == r.stats.total_package_bytes);
    ASTER_CHECK(r.stats.part_coverage_complete());
    ASTER_CHECK(r.stats.total_package_bytes == r.package.total_bytes());
    for (const auto& name : r.opaque_parts) {
        const auto* entry = r.bag.find(name + "#whole");
        ASTER_CHECK(entry != nullptr);
        const auto* part = r.package.part(name);
        ASTER_CHECK(part != nullptr);
        if (entry == nullptr || part == nullptr) continue;
        ASTER_CHECK(entry->raw_bytes == part->bytes);
        ASTER_CHECK(entry->checksum == PreserveBag::fnv1a64(
            ByteView{part->bytes.data(), part->bytes.size()}));
    }

    // sectPr 的 r:id 经 .rels 解析为实际 OPC 部件名
    ASTER_CHECK(r.referenced_parts.size() == 2);
    ASTER_CHECK(has_part(r.referenced_parts, "word/header1.xml"));
    ASTER_CHECK(has_part(r.referenced_parts, "word/footer1.xml"));
    for (const auto& name : r.referenced_parts) {
        ASTER_CHECK(r.package.contains(name));
    }

    const auto* span = section_span(r);
    ASTER_CHECK(span != nullptr);
    if (span == nullptr) return;
    const auto* node = r.document.node(span->node_id);
    ASTER_CHECK(node != nullptr && node->kind() == NodeKind::Section);
    if (node == nullptr) return;
    const auto& p = node->properties();
    ASTER_CHECK(p.get_as<std::string>("section:header-default") != nullptr);
    ASTER_CHECK(*p.get_as<std::string>("section:header-default") == "rId2");
    ASTER_CHECK(p.get_as<std::string>("section:footer-default") != nullptr);
    ASTER_CHECK(*p.get_as<std::string>("section:footer-default") == "rId3");
    ASTER_CHECK(*p.get_as<std::string>("fo:page-width") == "11906");
    ASTER_CHECK(*p.get_as<std::string>("fo:page-height") == "16838");
    ASTER_CHECK(*p.get_as<std::string>("fo:page-orientation") == "portrait");
    ASTER_CHECK(*p.get_as<std::string>("fo:margin-top") == "1440");
    ASTER_CHECK(*p.get_as<std::string>("fo:margin-right") == "1800");
    ASTER_CHECK(*p.get_as<std::string>("section:header-distance") == "720");
    ASTER_CHECK(*p.get_as<std::string>("section:footer-distance") == "720");
    ASTER_CHECK(*p.get_as<std::string>("fo:gutter") == "0");
    ASTER_CHECK(*p.get_as<std::string>("fo:column-count") == "2");
    ASTER_CHECK(*p.get_as<std::string>("fo:column-gap") == "425");
    ASTER_CHECK(*p.get_as<std::string>("section:type") == "nextPage");
    ASTER_CHECK(*p.get_as<std::string>("section:page-number-format") == "decimal");
    ASTER_CHECK(*p.get_as<std::string>("section:line-pitch") == "312");
    ASTER_CHECK(p.size() == 17);
}

void test_section_clean_roundtrip() {
    const auto zip = make_docx(kSectionXml);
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

void test_section_edit_preserves_opaque_parts() {
    const auto zip = make_docx(kSectionXml);
    auto imported = import_docx(ByteView{zip.data(), zip.size()});
    ASTER_CHECK(imported.has_value());
    if (!imported) return;
    DocxEditor editor{std::move(imported.value())};
    const auto para = editor.modelled_paragraph(0);
    ASTER_CHECK(para.has_value());
    if (!para) return;
    const auto set = editor.set_paragraph_text(para.value(), "Aster & <节属性> 编辑");
    ASTER_CHECK(set.has_value());
    ASTER_CHECK(editor.dirty_span_count() == 1);

    const auto saved = editor.save();
    ASTER_CHECK(saved.has_value());
    if (!saved) return;
    const auto out_pkg = default_opc_container().unpack(
        ByteView{saved.value().data(), saved.value().size()});
    ASTER_CHECK(out_pkg.has_value());
    if (!out_pkg) return;
    for (const auto& name : editor.result().opaque_parts) {
        const auto* a = editor.result().package.part(name);
        const auto* b = out_pkg.value().part(name);
        ASTER_CHECK(a != nullptr && b != nullptr && a->bytes == b->bytes);
    }
    const auto* out_doc = out_pkg.value().part("word/document.xml");
    ASTER_CHECK(out_doc != nullptr);
    if (out_doc == nullptr) return;
    const std::string_view out_xml = as_string(
        ByteView{out_doc->bytes.data(), out_doc->bytes.size()});
    ASTER_CHECK(out_xml.find("Aster &amp; &lt;节属性&gt; 编辑") != std::string_view::npos);
    ASTER_CHECK(out_xml.find("<w:pgSz w:w=\"11906\" w:h=\"16838\" w:orient=\"portrait\"/>") !=
                std::string_view::npos);
    ASTER_CHECK(out_xml.find("<w:headerReference w:type=\"default\" r:id=\"rId2\"/>") !=
                std::string_view::npos);

    auto reimported = import_docx(ByteView{saved.value().data(), saved.value().size()});
    ASTER_CHECK(reimported.has_value());
    if (!reimported) return;
    ASTER_CHECK(reimported.value().stats.modelled_sections == 1);
    ASTER_CHECK(reimported.value().stats.package_coverage_complete());
    ASTER_CHECK(reimported.value().referenced_parts.size() == 2);
    const auto* s = section_span(reimported.value());
    ASTER_CHECK(s != nullptr);
    if (s != nullptr) {
        const auto* n = reimported.value().document.node(s->node_id);
        ASTER_CHECK(n != nullptr &&
                    *n->properties().get_as<std::string>("fo:page-width") == "11906");
    }
}

void test_unknown_section_descends_to_preserved() {
    const auto zip = make_docx(kUnknownSectionXml);
    const auto imported = import_docx(ByteView{zip.data(), zip.size()});
    ASTER_CHECK(imported.has_value());
    if (!imported) return;
    const auto& r = imported.value();
    ASTER_CHECK(r.stats.modelled_sections == 0);
    ASTER_CHECK(r.stats.preserved_elements == 1);
    ASTER_CHECK(r.stats.dropped == 0);
    ASTER_CHECK(r.stats.byte_coverage_complete());
    ASTER_CHECK(r.stats.package_coverage_complete());
    ASTER_CHECK(r.referenced_parts.empty());
    ASTER_CHECK(section_span(r) == nullptr);
    for (const auto& s : r.spans) {
        if (s.role != SpanRole::BodyElement || s.state != NodeState::Preserved) continue;
        const auto* n = r.document.node(s.node_id);
        ASTER_CHECK(n != nullptr);
        if (n == nullptr) continue;
        const std::string_view payload = as_string(
            ByteView{n->preserved_payload().data(), n->preserved_payload().size()});
        ASTER_CHECK(payload.find("<w:pgBorders>") != std::string_view::npos);
    }
}

} // namespace

void register_docx_section_tests() {
    ASTER_CASE("docx 节属性建模与整包字节覆盖", test_section_modelled_and_package_coverage);
    ASTER_CASE("docx 节属性 clean 往返", test_section_clean_roundtrip);
    ASTER_CASE("docx 局部编辑保持不透明部件与节属性", test_section_edit_preserves_opaque_parts);
    ASTER_CASE("docx 未知节属性整段降级", test_unknown_section_descends_to_preserved);
}
