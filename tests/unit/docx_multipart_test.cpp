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
using aster::format::SpanRole;
using aster::format::default_opc_container;
using aster::format::export_docx_clean;
using aster::format::import_docx;
using aster::model::NodeKind;
using aster::model::NodeState;

constexpr std::string_view kDocXml =
    "<?xml version=\"1.0\" encoding=\"UTF-8\"?>"
    "<w:document xmlns:w=\"http://schemas.openxmlformats.org/wordprocessingml/2006/main\" "
    "xmlns:r=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships\">"
    "<w:body><w:p><w:r><w:t>正文 &amp; 主体</w:t></w:r></w:p>"
    "<w:sectPr><w:headerReference w:type=\"default\" r:id=\"rId2\"/>"
    "<w:footerReference w:type=\"default\" r:id=\"rId3\"/>"
    "<w:pgSz w:w=\"11906\" w:h=\"16838\"/></w:sectPr></w:body></w:document>";

constexpr std::string_view kHeaderXml =
    "<?xml version=\"1.0\" encoding=\"UTF-8\"?>"
    "<w:hdr xmlns:w=\"http://schemas.openxmlformats.org/wordprocessingml/2006/main\">"
    "<w:p><w:pPr><w:jc w:val=\"center\"/></w:pPr><w:r><w:t>页眉 &amp; 内容</w:t></w:r></w:p>"
    "</w:hdr>";

constexpr std::string_view kFooterXml =
    "<?xml version=\"1.0\" encoding=\"UTF-8\"?>"
    "<w:ftr xmlns:w=\"http://schemas.openxmlformats.org/wordprocessingml/2006/main\">"
    "<w:p><w:r><w:t>第 1 页 / 共 3 页</w:t></w:r></w:p></w:ftr>";

constexpr std::string_view kOpaqueHeaderXml =
    "<?xml version=\"1.0\"?><w:hdrEx xmlns:w=\"urn:unknown\">opaque</w:hdrEx>";

constexpr std::string_view kDocRelsXml =
    "<?xml version=\"1.0\"?>"
    "<Relationships xmlns=\"http://schemas.openxmlformats.org/package/2006/relationships\">"
    "<Relationship Id=\"rId2\" Type=\"urn:header\" Target=\"header1.xml\"/>"
    "<Relationship Id=\"rId3\" Type=\"urn:footer\" Target=\"footer1.xml\"/></Relationships>";

void add_part(OpcPackage& pkg, std::string_view name, std::string_view content) {
    OpcPart part;
    part.name = std::string(name);
    const auto v = as_bytes(content);
    part.bytes.assign(v.begin(), v.end());
    part.compression_method = 8;
    (void)pkg.add_part(std::move(part));
}

ByteBuffer make_docx(std::string_view header_xml = kHeaderXml,
                     std::string_view footer_xml = kFooterXml) {
    OpcPackage pkg;
    add_part(pkg, "[Content_Types].xml", "<Types/>");
    add_part(pkg, "_rels/.rels", "<Relationships/>");
    add_part(pkg, "word/document.xml", kDocXml);
    add_part(pkg, "word/_rels/document.xml.rels", kDocRelsXml);
    add_part(pkg, "word/header1.xml", header_xml);
    add_part(pkg, "word/footer1.xml", footer_xml);
    return default_opc_container().pack(pkg).value();
}

bool has(const std::vector<std::string>& v, std::string_view name) {
    return std::find(v.begin(), v.end(), name) != v.end();
}

std::string paragraph_text(const aster::format::DocxImportResult& r, std::size_t index) {
    std::vector<aster::base::NodeId> paragraphs;
    // 与 DocxEditor::modelled_paragraph 相同的前序顺序
    struct Walk {
        static void go(const aster::model::Document& doc, aster::base::NodeId id,
                       std::vector<aster::base::NodeId>& out) {
            const auto* n = doc.node(id);
            if (n == nullptr) return;
            if (n->kind() == NodeKind::Paragraph && n->state() == NodeState::Modelled) {
                out.push_back(id);
            }
            for (const auto c : n->children()) go(doc, c, out);
        }
    };
    Walk::go(r.document, r.document.root(), paragraphs);
    if (index >= paragraphs.size()) return {};
    const auto* p = r.document.node(paragraphs[index]);
    if (p == nullptr || p->children().empty()) return {};
    const auto* run = r.document.node(p->children()[0]);
    const auto* text = run->properties().get_as<std::string>("text");
    return text ? *text : std::string{};
}

void test_multipart_span_anchoring() {
    const auto zip = make_docx();
    const auto imported = import_docx(ByteView{zip.data(), zip.size()});
    ASTER_CHECK(imported.has_value());
    if (!imported) return;
    const auto& r = imported.value();

    ASTER_CHECK(r.stats.modelled_parts == 3);
    ASTER_CHECK(r.stats.modelled_paragraphs == 3);
    ASTER_CHECK(r.stats.modelled_sections == 1);
    ASTER_CHECK(r.stats.preserved_elements == 0);
    ASTER_CHECK(r.stats.dropped == 0);
    ASTER_CHECK(r.stats.part_coverage_complete());
    ASTER_CHECK(r.stats.byte_coverage_complete());
    ASTER_CHECK(r.stats.package_coverage_complete());
    ASTER_CHECK(r.bag.verify_integrity());
    ASTER_CHECK(r.package.verify_preserved(r.bag));
    ASTER_CHECK(r.bag.entry_count() == r.stats.span_count + r.opaque_parts.size());
    ASTER_CHECK(has(r.modelled_parts, "word/document.xml"));
    ASTER_CHECK(has(r.modelled_parts, "word/header1.xml"));
    ASTER_CHECK(has(r.modelled_parts, "word/footer1.xml"));
    ASTER_CHECK(r.referenced_parts.size() == 2);
    ASTER_CHECK(r.opaque_parts.size() == 3);

    // 每个 span 的 part_name 与 key 前缀一致，且各部件可独立重建
    for (const auto& s : r.spans) {
        ASTER_CHECK(has(r.modelled_parts, s.part_name));
        ASTER_CHECK(s.key.size() > s.part_name.size());
        ASTER_CHECK(s.key.compare(0, s.part_name.size(), s.part_name) == 0);
        ASTER_CHECK(s.key[s.part_name.size()] == '#');
        const auto* entry = r.bag.find(s.key);
        ASTER_CHECK(entry != nullptr);
    }
    for (const auto& name : r.modelled_parts) {
        const auto rebuilt = r.rebuild_part_xml(name);
        ASTER_CHECK(rebuilt.has_value());
        const auto it = r.original_part_bytes.find(name);
        ASTER_CHECK(it != r.original_part_bytes.end());
        if (rebuilt && it != r.original_part_bytes.end()) {
            ASTER_CHECK(rebuilt.value() == it->second);
        }
        const auto* part = r.package.part(name);
        ASTER_CHECK(part != nullptr);
        if (part != nullptr && it != r.original_part_bytes.end()) {
            ASTER_CHECK(part->bytes == it->second);
        }
    }
    const auto doc = r.rebuild_document_xml();
    ASTER_CHECK(doc.has_value() && doc.value() == r.original_document_xml);
    ASTER_CHECK(!r.rebuild_part_xml("word/unknown.xml").has_value());
    for (const auto& name : r.opaque_parts) {
        ASTER_CHECK(r.bag.find(name + "#whole") != nullptr);
    }

    // UDM 中页眉/页脚是独立的 HeaderFooter 容器子树
    std::size_t containers = 0;
    for (const auto child : r.document.node(r.document.root())->children()) {
        const auto* n = r.document.node(child);
        if (n == nullptr || n->kind() != NodeKind::HeaderFooter) continue;
        ++containers;
        const auto* part = n->properties().get_as<std::string>("part:name");
        ASTER_CHECK(part != nullptr);
        ASTER_CHECK(n->children().size() == 1);
        const auto* p = r.document.node(n->children()[0]);
        ASTER_CHECK(p != nullptr && p->kind() == NodeKind::Paragraph);
    }
    ASTER_CHECK(containers == 2);
    ASTER_CHECK(paragraph_text(r, 0) == "正文 & 主体");
    ASTER_CHECK(paragraph_text(r, 1) == "页眉 & 内容");
    ASTER_CHECK(paragraph_text(r, 2) == "第 1 页 / 共 3 页");
}

void test_multipart_clean_roundtrip() {
    const auto zip = make_docx();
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
    for (const auto* a : imported.value().package.ordered_parts()) {
        const auto* b = out_pkg.value().part(a->name);
        ASTER_CHECK(b != nullptr && a->bytes == b->bytes);
    }
    ASTER_CHECK(out_pkg.value().verify_preserved(imported.value().bag));
}

void test_header_local_edit_only_touches_header_part() {
    const auto zip = make_docx();
    auto imported = import_docx(ByteView{zip.data(), zip.size()});
    ASTER_CHECK(imported.has_value());
    if (!imported) return;
    DocxEditor editor{std::move(imported.value())};
    const auto para = editor.modelled_paragraph(1);  // 页眉段落
    ASTER_CHECK(para.has_value());
    if (!para) return;
    const auto* parent = editor.document().node(
        editor.document().node(para.value())->parent());
    ASTER_CHECK(parent != nullptr && parent->kind() == NodeKind::HeaderFooter);

    const auto set = editor.set_paragraph_text(para.value(), "Aster & <页眉> 局部编辑");
    ASTER_CHECK(set.has_value());
    ASTER_CHECK(editor.dirty_span_count() == 1);
    std::size_t dirty_header = 0;
    for (const auto& s : editor.result().spans) {
        if (s.patched_bytes.has_value() && s.part_name == "word/header1.xml") ++dirty_header;
    }
    ASTER_CHECK(dirty_header == 1);

    const auto saved = editor.save();
    ASTER_CHECK(saved.has_value());
    if (!saved) return;
    const auto out_pkg = default_opc_container().unpack(
        ByteView{saved.value().data(), saved.value().size()});
    ASTER_CHECK(out_pkg.has_value());
    if (!out_pkg) return;
    std::size_t changed = 0;
    for (const auto* a : editor.result().package.ordered_parts()) {
        const auto* b = out_pkg.value().part(a->name);
        ASTER_CHECK(b != nullptr);
        if (b != nullptr && a->bytes != b->bytes) {
            ++changed;
            ASTER_CHECK(a->name == "word/header1.xml");
        }
    }
    ASTER_CHECK(changed == 1);
    const auto* hdr = out_pkg.value().part("word/header1.xml");
    ASTER_CHECK(hdr != nullptr);
    if (hdr == nullptr) return;
    const std::string_view hdr_xml = as_string(ByteView{hdr->bytes.data(), hdr->bytes.size()});
    ASTER_CHECK(hdr_xml.find("Aster &amp; &lt;页眉&gt; 局部编辑") != std::string_view::npos);
    ASTER_CHECK(hdr_xml.find("<w:jc w:val=\"center\"/>") != std::string_view::npos);

    auto reimported = import_docx(ByteView{saved.value().data(), saved.value().size()});
    ASTER_CHECK(reimported.has_value());
    if (!reimported) return;
    ASTER_CHECK(reimported.value().stats.modelled_parts == 3);
    ASTER_CHECK(reimported.value().stats.modelled_sections == 1);
    ASTER_CHECK(reimported.value().stats.package_coverage_complete());
    ASTER_CHECK(paragraph_text(reimported.value(), 1) == "Aster & <页眉> 局部编辑");
}

void test_footer_local_edit_and_document_edit() {
    const auto zip = make_docx();
    auto imported = import_docx(ByteView{zip.data(), zip.size()});
    ASTER_CHECK(imported.has_value());
    if (!imported) return;
    DocxEditor editor{std::move(imported.value())};
    const auto footer = editor.modelled_paragraph(2);
    ASTER_CHECK(footer.has_value());
    if (!footer) return;
    ASTER_CHECK(editor.set_paragraph_text(footer.value(), "页脚已改 / 共 9 页").has_value());
    const auto body = editor.modelled_paragraph(0);
    ASTER_CHECK(body.has_value());
    if (!body) return;
    ASTER_CHECK(editor.set_paragraph_text(body.value(), "正文已改").has_value());
    ASTER_CHECK(editor.dirty_span_count() == 2);  // 两个部件各一个脏 span

    const auto saved = editor.save();
    ASTER_CHECK(saved.has_value());
    if (!saved) return;
    const auto out_pkg = default_opc_container().unpack(
        ByteView{saved.value().data(), saved.value().size()});
    ASTER_CHECK(out_pkg.has_value());
    if (!out_pkg) return;
    std::size_t changed = 0;
    for (const auto* a : editor.result().package.ordered_parts()) {
        const auto* b = out_pkg.value().part(a->name);
        if (b != nullptr && a->bytes != b->bytes) {
            ++changed;
            ASTER_CHECK(a->name == "word/document.xml" || a->name == "word/footer1.xml");
        }
    }
    ASTER_CHECK(changed == 2);
    auto reimported = import_docx(ByteView{saved.value().data(), saved.value().size()});
    ASTER_CHECK(reimported.has_value());
    if (!reimported) return;
    ASTER_CHECK(paragraph_text(reimported.value(), 0) == "正文已改");
    ASTER_CHECK(paragraph_text(reimported.value(), 1) == "页眉 & 内容");
    ASTER_CHECK(paragraph_text(reimported.value(), 2) == "页脚已改 / 共 9 页");
    const auto exported = export_docx_clean(reimported.value());
    ASTER_CHECK(exported.has_value());
}

void test_unmodellable_header_stays_opaque() {
    const auto zip = make_docx(kOpaqueHeaderXml);
    const auto imported = import_docx(ByteView{zip.data(), zip.size()});
    ASTER_CHECK(imported.has_value());
    if (!imported) return;
    const auto& r = imported.value();
    ASTER_CHECK(r.stats.modelled_parts == 2);  // document.xml + footer1
    ASTER_CHECK(!has(r.modelled_parts, "word/header1.xml"));
    ASTER_CHECK(has(r.opaque_parts, "word/header1.xml"));
    ASTER_CHECK(r.bag.find("word/header1.xml#whole") != nullptr);
    ASTER_CHECK(r.referenced_parts.size() == 2);
    ASTER_CHECK(r.stats.part_coverage_complete());
    ASTER_CHECK(r.stats.package_coverage_complete());
    ASTER_CHECK(r.package.verify_preserved(r.bag));
    ASTER_CHECK(paragraph_text(r, 1) == "第 1 页 / 共 3 页");
}

} // namespace

void register_docx_multipart_tests() {
    ASTER_CASE("docx 多部件 span 锚定与 UDM 子树", test_multipart_span_anchoring);
    ASTER_CASE("docx 多部件 clean 往返", test_multipart_clean_roundtrip);
    ASTER_CASE("docx 页眉局部编辑只改动页眉部件", test_header_local_edit_only_touches_header_part);
    ASTER_CASE("docx 页脚与正文同时编辑", test_footer_local_edit_and_document_edit);
    ASTER_CASE("docx 不可建模的页眉保持整部件不透明", test_unmodellable_header_stays_opaque);
}
