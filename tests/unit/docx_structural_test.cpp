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
using aster::format::import_docx;
using aster::model::PropertyValue;

constexpr std::string_view kDocXml =
    "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\n"
    "<w:document xmlns:w=\"http://schemas.openxmlformats.org/wordprocessingml/2006/main\" "
    "xmlns:r=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships\">"
    "<w:body>"
    "<w:p><w:pPr><w:pStyle w:val=\"Normal\"/></w:pPr>"
    "<w:r><w:t>第一段</w:t></w:r>"
    "<w:r><w:rPr><w:b/><w:sz w:val=\"28\"/></w:rPr><w:t xml:space=\"preserve\"> 加粗</w:t></w:r>"
    "</w:p>"
    "<w:p><w:r><w:t>第二段</w:t></w:r></w:p>"
    "<w:tbl><w:tr><w:tc><w:p><w:r><w:t>单元格</w:t></w:r></w:p></w:tc></w:tr></w:tbl>"
    "<w:p><w:r><w:fldChar w:fldCharType=\"begin\"/></w:r></w:p>"
    "<w:sectPr><w:headerReference w:type=\"default\" r:id=\"rId2\"/>"
    "<w:pgSz w:w=\"11906\" w:h=\"16838\"/></w:sectPr>"
    "</w:body></w:document>";

constexpr std::string_view kHeaderXml =
    "<?xml version=\"1.0\" encoding=\"UTF-8\"?>"
    "<w:hdr xmlns:w=\"http://schemas.openxmlformats.org/wordprocessingml/2006/main\">"
    "<w:p><w:r><w:t>Aster 页眉</w:t></w:r></w:p></w:hdr>";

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
    return aster::format::default_opc_container().pack(pkg).value();
}

std::string part_xml(const ByteBuffer& zip, std::string_view part) {
    const auto pkg = aster::format::default_opc_container().unpack(
        ByteView{zip.data(), zip.size()});
    if (!pkg) return {};
    const auto* p = pkg.value().part(part);
    return p == nullptr ? std::string{}
                        : std::string{as_string(ByteView{p->bytes.data(), p->bytes.size()})};
}

std::vector<std::string> run_texts(const DocxEditor& editor, NodeId para) {
    std::vector<std::string> out;
    for (const auto child : editor.document().node(para)->children()) {
        const auto* n = editor.document().node(child);
        if (n == nullptr || n->kind() != aster::model::NodeKind::Run) continue;
        const auto* t = n->properties().get_as<std::string>("text");
        out.push_back(t ? *t : std::string{});
    }
    return out;
}

void test_append_run() {
    const auto zip = make_docx();
    auto imported = import_docx(ByteView{zip.data(), zip.size()});
    ASTER_CHECK(imported.has_value());
    if (!imported) return;
    DocxEditor editor{std::move(imported.value())};
    const auto para = editor.modelled_paragraph(0);
    ASTER_CHECK(para.has_value());
    if (!para) return;
    const auto added = editor.append_run(para.value(), " 追加 & <文本>");
    ASTER_CHECK(added.has_value());
    ASTER_CHECK(editor.dirty_span_count() == 1);
    const auto texts = run_texts(editor, para.value());
    ASTER_CHECK(texts.size() == 3);
    ASTER_CHECK(texts[2] == " 追加 & <文本>");

    const auto saved = editor.save();
    ASTER_CHECK(saved.has_value());
    if (!saved) return;
    const auto xml = part_xml(saved.value(), "word/document.xml");
    ASTER_CHECK(xml.find("<w:t> 追加 &amp; &lt;文本&gt;</w:t>") != std::string::npos);
    ASTER_CHECK(xml.find("<w:rPr><w:b/><w:sz w:val=\"28\"/></w:rPr>") != std::string::npos);
    ASTER_CHECK(xml.find("<w:pPr><w:pStyle w:val=\"Normal\"/></w:pPr>") != std::string::npos);
    ASTER_CHECK(xml.find("<w:fldChar w:fldCharType=\"begin\"/>") != std::string::npos);
    auto reimported = import_docx(ByteView{saved.value().data(), saved.value().size()});
    ASTER_CHECK(reimported.has_value());
    if (reimported) {
        ASTER_CHECK(reimported.value().stats.modelled_runs == 5);  // 原 4 + 新增 1
        ASTER_CHECK(reimported.value().stats.dropped == 0);
        ASTER_CHECK(reimported.value().stats.package_coverage_complete());
        DocxEditor reeditor{std::move(reimported.value())};
        const auto rt = run_texts(reeditor, reeditor.modelled_paragraph(0).value());
        ASTER_CHECK(rt.size() == 3 && rt[2] == " 追加 & <文本>");
    }
}

void test_insert_run_at_middle() {
    const auto zip = make_docx();
    auto imported = import_docx(ByteView{zip.data(), zip.size()});
    ASTER_CHECK(imported.has_value());
    if (!imported) return;
    DocxEditor editor{std::move(imported.value())};
    const auto para = editor.modelled_paragraph(0);
    ASTER_CHECK(para.has_value());
    if (!para) return;
    ASTER_CHECK(editor.insert_run(para.value(), 1, "中间").has_value());
    const auto texts = run_texts(editor, para.value());
    ASTER_CHECK(texts.size() == 3);
    ASTER_CHECK(texts[0] == "第一段" && texts[1] == "中间" && texts[2] == " 加粗");
    const auto saved = editor.save();
    ASTER_CHECK(saved.has_value());
    if (!saved) return;
    auto reimported = import_docx(ByteView{saved.value().data(), saved.value().size()});
    ASTER_CHECK(reimported.has_value());
    if (reimported) {
        DocxEditor reeditor{std::move(reimported.value())};
        const auto rt = run_texts(reeditor, reeditor.modelled_paragraph(0).value());
        ASTER_CHECK(rt.size() == 3 && rt[0] == "第一段" && rt[1] == "中间" &&
                    rt[2] == " 加粗");
    }
}

void test_erase_run() {
    const auto zip = make_docx();
    auto imported = import_docx(ByteView{zip.data(), zip.size()});
    ASTER_CHECK(imported.has_value());
    if (!imported) return;
    DocxEditor editor{std::move(imported.value())};
    const auto para = editor.modelled_paragraph(0);
    ASTER_CHECK(para.has_value());
    if (!para) return;
    const auto r0 = editor.run_at(para.value(), 0);
    ASTER_CHECK(r0.has_value());
    if (!r0) return;
    ASTER_CHECK(editor.erase_run(r0.value()).has_value());
    ASTER_CHECK(editor.document().node(r0.value()) == nullptr);
    ASTER_CHECK(editor.dirty_span_count() == 1);

    const auto saved = editor.save();
    ASTER_CHECK(saved.has_value());
    if (!saved) return;
    const auto xml = part_xml(saved.value(), "word/document.xml");
    ASTER_CHECK(xml.find("<w:t>第一段</w:t>") == std::string::npos);
    ASTER_CHECK(xml.find("<w:t xml:space=\"preserve\"> 加粗</w:t>") != std::string::npos);
    ASTER_CHECK(xml.find("<w:pPr><w:pStyle w:val=\"Normal\"/></w:pPr>") != std::string::npos);
    auto reimported = import_docx(ByteView{saved.value().data(), saved.value().size()});
    ASTER_CHECK(reimported.has_value());
    if (reimported) {
        ASTER_CHECK(reimported.value().stats.modelled_runs == 3);  // 原 4 - 1
        ASTER_CHECK(reimported.value().stats.dropped == 0);
        DocxEditor reeditor{std::move(reimported.value())};
        const auto rt = run_texts(reeditor, reeditor.modelled_paragraph(0).value());
        ASTER_CHECK(rt.size() == 1 && rt[0] == " 加粗");
    }
}

void test_run_style_patch() {
    const auto zip = make_docx();
    auto imported = import_docx(ByteView{zip.data(), zip.size()});
    ASTER_CHECK(imported.has_value());
    if (!imported) return;
    DocxEditor editor{std::move(imported.value())};
    const auto p0 = editor.modelled_paragraph(0);
    const auto p1 = editor.modelled_paragraph(1);
    ASTER_CHECK(p0.has_value() && p1.has_value());
    if (!p0 || !p1) return;
    const auto styled = editor.run_at(p0.value(), 1);
    const auto plain = editor.run_at(p1.value(), 0);
    ASTER_CHECK(styled.has_value() && plain.has_value());
    if (!styled || !plain) return;

    // 无 w:rPr 的 Run 新增加粗
    ASTER_CHECK(editor.set_run_property(plain.value(), "fo:b",
                                        PropertyValue{std::string{"true"}}).has_value());
    // 已有 w:rPr 的 Run 修改字号、追加斜体、关闭加粗
    ASTER_CHECK(editor.set_run_property(styled.value(), "fo:font-size",
                                        PropertyValue{std::string{"36"}}).has_value());
    ASTER_CHECK(editor.set_run_property(styled.value(), "fo:i",
                                        PropertyValue{true}).has_value());
    ASTER_CHECK(editor.set_run_property(styled.value(), "fo:b",
                                        PropertyValue{false}).has_value());
    ASTER_CHECK(editor.dirty_span_count() == 2);

    const auto saved = editor.save();
    ASTER_CHECK(saved.has_value());
    if (!saved) return;
    const auto xml = part_xml(saved.value(), "word/document.xml");
    ASTER_CHECK(xml.find("<w:rPr><w:b/></w:rPr>") != std::string::npos);
    ASTER_CHECK(xml.find("<w:b w:val=\"0\"/>") != std::string::npos);
    ASTER_CHECK(xml.find("<w:i/>") != std::string::npos);
    ASTER_CHECK(xml.find("<w:sz w:val=\"36\"/>") != std::string::npos);
    ASTER_CHECK(xml.find("<w:t xml:space=\"preserve\"> 加粗</w:t>") != std::string::npos);
    ASTER_CHECK(xml.find("<w:t>第二段</w:t>") != std::string::npos);

    auto reimported = import_docx(ByteView{saved.value().data(), saved.value().size()});
    ASTER_CHECK(reimported.has_value());
    if (!reimported) return;
    DocxEditor reeditor{std::move(reimported.value())};
    const auto s2 = reeditor.run_at(reeditor.modelled_paragraph(0).value(), 1);
    const auto p2 = reeditor.run_at(reeditor.modelled_paragraph(1).value(), 0);
    ASTER_CHECK(s2.has_value() && p2.has_value());
    if (!s2 || !p2) return;
    const auto& sp = reeditor.document().node(s2.value())->properties();
    ASTER_CHECK(*sp.get_as<std::string>("fo:font-size") == "36");
    ASTER_CHECK(*sp.get_as<std::string>("fo:b") == "0");
    ASTER_CHECK(*sp.get_as<std::string>("fo:i") == "true");
    const auto& pp = reeditor.document().node(p2.value())->properties();
    ASTER_CHECK(*pp.get_as<std::string>("fo:b") == "true");
}

void test_mixed_structural_edits() {
    const auto zip = make_docx();
    auto imported = import_docx(ByteView{zip.data(), zip.size()});
    ASTER_CHECK(imported.has_value());
    if (!imported) return;
    DocxEditor editor{std::move(imported.value())};
    const auto p0 = editor.modelled_paragraph(0);
    ASTER_CHECK(p0.has_value());
    if (!p0) return;
    const auto r1 = editor.run_at(p0.value(), 1);
    ASTER_CHECK(r1.has_value());
    if (!r1) return;
    ASTER_CHECK(editor.set_run_text(r1.value(), " 混合 & 编辑").has_value());
    ASTER_CHECK(editor.set_run_property(r1.value(), "fo:u",
                                        PropertyValue{std::string{"single"}}).has_value());
    ASTER_CHECK(editor.erase_run(editor.run_at(p0.value(), 0).value()).has_value());
    ASTER_CHECK(editor.append_run(p0.value(), " 尾部新增").has_value());
    ASTER_CHECK(editor.dirty_span_count() == 1);

    const auto saved = editor.save();
    ASTER_CHECK(saved.has_value());
    if (!saved) return;
    const auto xml = part_xml(saved.value(), "word/document.xml");
    ASTER_CHECK(xml.find("<w:t>第一段</w:t>") == std::string::npos);
    ASTER_CHECK(xml.find("<w:u w:val=\"single\"/>") != std::string::npos);
    ASTER_CHECK(xml.find("> 混合 &amp; 编辑</w:t>") != std::string::npos);
    ASTER_CHECK(xml.find("<w:t> 尾部新增</w:t>") != std::string::npos);
    auto reimported = import_docx(ByteView{saved.value().data(), saved.value().size()});
    ASTER_CHECK(reimported.has_value());
    if (reimported) {
        ASTER_CHECK(reimported.value().stats.modelled_runs == 4);  // 4 - 1 + 1
        ASTER_CHECK(reimported.value().stats.dropped == 0);
        ASTER_CHECK(reimported.value().stats.package_coverage_complete());
        DocxEditor reeditor{std::move(reimported.value())};
        const auto rt = run_texts(reeditor, reeditor.modelled_paragraph(0).value());
        ASTER_CHECK(rt.size() == 2 && rt[0] == " 混合 & 编辑" && rt[1] == " 尾部新增");
    }
}

void test_multipart_structural_edit() {
    const auto zip = make_docx(true);
    auto imported = import_docx(ByteView{zip.data(), zip.size()});
    ASTER_CHECK(imported.has_value());
    if (!imported) return;
    DocxEditor editor{std::move(imported.value())};
    const auto p4 = editor.modelled_paragraph(3);  // 页眉段落
    ASTER_CHECK(p4.has_value());
    if (!p4) return;
    ASTER_CHECK(editor.append_run(p4.value(), " / 新增页眉").has_value());
    const auto saved = editor.save();
    ASTER_CHECK(saved.has_value());
    if (!saved) return;
    const auto hdr = part_xml(saved.value(), "word/header1.xml");
    ASTER_CHECK(hdr.find("<w:t> / 新增页眉</w:t>") != std::string::npos);
    const auto& in_pkg = editor.result().package;
    const auto out_pkg = aster::format::default_opc_container().unpack(
        ByteView{saved.value().data(), saved.value().size()});
    ASTER_CHECK(out_pkg.has_value());
    if (out_pkg) {
        const auto* doc_before = in_pkg.part("word/document.xml");
        const auto* doc_after = out_pkg.value().part("word/document.xml");
        ASTER_CHECK(doc_before != nullptr && doc_after != nullptr &&
                    doc_before->bytes == doc_after->bytes);
    }
    auto reimported = import_docx(ByteView{saved.value().data(), saved.value().size()});
    ASTER_CHECK(reimported.has_value());
    if (reimported) {
        ASTER_CHECK(reimported.value().stats.modelled_parts == 2);
        ASTER_CHECK(reimported.value().stats.package_coverage_complete());
    }
}

void test_structural_edit_rejections() {
    const auto zip = make_docx();
    auto imported = import_docx(ByteView{zip.data(), zip.size()});
    ASTER_CHECK(imported.has_value());
    if (!imported) return;

    // 在 Preserved 字段段落上挂一个 Run（外部构造）
    const auto preserved_runs = imported.value().document.create_node(
        aster::model::NodeKind::Run);
    ASTER_CHECK(preserved_runs.has_value());
    if (!preserved_runs) return;
    for (const auto& s : imported.value().spans) {
        if (s.state == aster::model::NodeState::Preserved &&
            s.role == aster::format::SpanRole::BodyElement) {
            (void)imported.value().document.append(s.node_id, preserved_runs.value());
            break;
        }
    }

    DocxEditor editor{std::move(imported.value())};
    const auto p0 = editor.modelled_paragraph(0);
    ASTER_CHECK(p0.has_value());
    if (!p0) return;
    const auto r0 = editor.run_at(p0.value(), 0);
    ASTER_CHECK(r0.has_value());
    if (!r0) return;
    ASTER_CHECK(!editor.run_at(p0.value(), 99).has_value());

    // 不支持的样式键：UnsupportedFormat，且 UDM 与补丁均不变
    const auto bad_style = editor.set_run_property(
        r0.value(), "fo:unknown", PropertyValue{std::string{"x"}});
    ASTER_CHECK(!bad_style.has_value());
    ASTER_CHECK(bad_style.error().code == ErrorCode::UnsupportedFormat);
    ASTER_CHECK(editor.is_clean());

    // Preserved 字段段落上的 Run 应返回 PreservedOnly
    const auto bad_text = editor.set_run_text(preserved_runs.value(), "x");
    ASTER_CHECK(!bad_text.has_value());
    ASTER_CHECK(bad_text.error().code == ErrorCode::PreservedOnly);
    const auto bad_style2 = editor.set_run_property(
        preserved_runs.value(), "fo:b", PropertyValue{true});
    ASTER_CHECK(!bad_style2.has_value());
    ASTER_CHECK(bad_style2.error().code == ErrorCode::PreservedOnly);
    const auto bad_erase = editor.erase_run(preserved_runs.value());
    ASTER_CHECK(!bad_erase.has_value());
    ASTER_CHECK(bad_erase.error().code == ErrorCode::PreservedOnly);
    ASTER_CHECK(editor.is_clean());
}

} // namespace

void register_docx_structural_tests() {
    ASTER_CASE("docx 追加 Run 的局部重序列化", test_append_run);
    ASTER_CASE("docx 中间插入 Run", test_insert_run_at_middle);
    ASTER_CASE("docx 删除 Run", test_erase_run);
    ASTER_CASE("docx Run 样式属性补丁", test_run_style_patch);
    ASTER_CASE("docx 文本+样式+增删混合编辑", test_mixed_structural_edits);
    ASTER_CASE("docx 页眉多部件结构性编辑", test_multipart_structural_edit);
    ASTER_CASE("docx 结构性编辑的拒绝边界", test_structural_edit_rejections);
}
