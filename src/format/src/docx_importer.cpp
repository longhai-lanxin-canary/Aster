#include <aster/format/docx_importer.hpp>
#include <aster/format/xml_scanner.hpp>

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

namespace aster::format {
namespace {

using base::Byte;
using base::ByteBuffer;
using base::ByteView;
using base::Error;
using base::ErrorCode;
using base::NodeId;
using model::Document;
using model::NodeKind;
using model::NodeState;

constexpr std::string_view kDocumentXml = "word/document.xml";

template <std::size_t N>
bool in_list(std::string_view name, const std::array<std::string_view, N>& list) {
    return std::find(list.begin(), list.end(), name) != list.end();
}

template <std::size_t N>
bool children_in_list(const XmlScanResult& scan, const XmlElementSpan& parent,
                      const std::array<std::string_view, N>& list) {
    for (const auto& child : xml_direct_children(scan, parent)) {
        if (!in_list(child.name, list)) {
            return false;
        }
    }
    return true;
}

// UDM v1 建模白名单。任何不在白名单内的后代都会导致整个 body 顶层元素降级为 Preserved。
constexpr std::array<std::string_view, 2> kParaChildren = {"w:pPr", "w:r"};
constexpr std::array<std::string_view, 4> kRunChildren = {"w:rPr", "w:t", "w:br", "w:tab"};
constexpr std::array<std::string_view, 9> kPprChildren = {
    "w:pStyle", "w:jc", "w:spacing", "w:ind", "w:rPr",
    "w:keepNext", "w:keepLines", "w:pageBreakBefore", "w:widowControl"};
constexpr std::array<std::string_view, 13> kRprChildren = {
    "w:rFonts", "w:b", "w:bCs", "w:i", "w:iCs", "w:u", "w:sz", "w:szCs",
    "w:color", "w:highlight", "w:strike", "w:vertAlign", "w:lang"};

constexpr std::array<std::string_view, 3> kTblChildren = {"w:tblPr", "w:tblGrid", "w:tr"};
constexpr std::array<std::string_view, 8> kTblPrChildren = {
    "w:tblStyle", "w:tblW", "w:jc", "w:tblBorders", "w:tblLayout",
    "w:tblCellMar", "w:tblLook", "w:tblInd"};
constexpr std::array<std::string_view, 1> kGridChildren = {"w:gridCol"};
constexpr std::array<std::string_view, 2> kRowChildren = {"w:trPr", "w:tc"};
constexpr std::array<std::string_view, 5> kTrPrChildren = {
    "w:trHeight", "w:tblHeader", "w:jc", "w:cantSplit", "w:gridBefore"};
constexpr std::array<std::string_view, 2> kCellChildren = {"w:tcPr", "w:p"};
constexpr std::array<std::string_view, 8> kTcPrChildren = {
    "w:tcW", "w:gridSpan", "w:hMerge", "w:vMerge", "w:tcBorders",
    "w:shd", "w:vAlign", "w:tcMar"};
constexpr std::array<std::string_view, 10> kSectPrChildren = {
    "w:headerReference", "w:footerReference", "w:footnotePr", "w:endnotePr",
    "w:type", "w:pgSz", "w:pgMar", "w:pgNumType", "w:cols", "w:docGrid"};

/// 纯校验：不创建任何 UDM 节点，保证「先完整校验、再整体建模」，
/// 避免白名单中途失败在文档中留下孤立节点。
bool validate_paragraph(const XmlScanResult& scan, const XmlElementSpan& para) {
    if (para.self_closing || !children_in_list(scan, para, kParaChildren)) {
        return false;
    }
    for (const auto& child : xml_direct_children(scan, para)) {
        if (child.name == "w:pPr") {
            if (!children_in_list(scan, child, kPprChildren)) return false;
        } else if (child.name == "w:r") {
            if (!children_in_list(scan, child, kRunChildren)) return false;
            for (const auto& rc : xml_direct_children(scan, child)) {
                if (rc.name == "w:rPr" && !children_in_list(scan, rc, kRprChildren)) {
                    return false;
                }
            }
        }
    }
    return true;
}

bool validate_table(const XmlScanResult& scan, const XmlElementSpan& tbl) {
    if (tbl.self_closing || !children_in_list(scan, tbl, kTblChildren)) {
        return false;
    }
    for (const auto& child : xml_direct_children(scan, tbl)) {
        if (child.name == "w:tblPr") {
            if (!children_in_list(scan, child, kTblPrChildren)) return false;
        } else if (child.name == "w:tblGrid") {
            if (!children_in_list(scan, child, kGridChildren)) return false;
        } else if (child.name == "w:tr") {
            if (!children_in_list(scan, child, kRowChildren)) return false;
            for (const auto& rc : xml_direct_children(scan, child)) {
                if (rc.name == "w:trPr") {
                    if (!children_in_list(scan, rc, kTrPrChildren)) return false;
                } else if (rc.name == "w:tc") {
                    if (!children_in_list(scan, rc, kCellChildren)) return false;
                    for (const auto& cc : xml_direct_children(scan, rc)) {
                        if (cc.name == "w:tcPr") {
                            if (!children_in_list(scan, cc, kTcPrChildren)) return false;
                        } else if (cc.name == "w:p") {
                            if (!validate_paragraph(scan, cc)) return false;
                        }
                    }
                }
            }
        }
    }
    return true;
}

/// 把已通过白名单校验的 w:p 建模为 Paragraph + Run，挂到 parent 下
std::optional<NodeId> model_paragraph(std::string_view sv, const XmlScanResult& scan,
                                      const XmlElementSpan& para, Document& doc,
                                      NodeId parent, ImportStats& stats) {
    const auto para_id = doc.create_node(NodeKind::Paragraph);
    if (!para_id) return std::nullopt;
    auto* para_node = doc.node(para_id.value());

    for (const auto& child : xml_direct_children(scan, para)) {
        if (child.name == "w:pPr") {
            for (const auto& ppr : xml_direct_children(scan, child)) {
                if (ppr.name == "w:pStyle") {
                    if (auto style = xml_attribute(sv, ppr, "w:val")) {
                        para_node->set_property("style:id", *style);
                    }
                } else if (ppr.name == "w:jc") {
                    if (auto align = xml_attribute(sv, ppr, "w:val")) {
                        para_node->set_property("fo:text-align", *align);
                    }
                }
            }
            continue;
        }
        if (child.name != "w:r") continue;

        const auto run_id = doc.create_node(NodeKind::Run);
        if (!run_id) return std::nullopt;
        auto* run_node = doc.node(run_id.value());

        std::string text;
        bool has_break = false;
        bool has_tab = false;
        for (const auto& rc : xml_direct_children(scan, child)) {
            if (rc.name == "w:t" && !rc.self_closing) {
                std::size_t text_end = sv.find('<', rc.open_tag_end);
                if (text_end == std::string_view::npos || text_end > rc.end) {
                    text_end = rc.end;
                }
                if (text_end > rc.open_tag_end) {
                    text += decode_xml_text(sv.substr(rc.open_tag_end,
                                                      text_end - rc.open_tag_end));
                }
            } else if (rc.name == "w:br") {
                has_break = true;
            } else if (rc.name == "w:tab") {
                has_tab = true;
            } else if (rc.name == "w:rPr") {
                for (const auto& rpr : xml_direct_children(scan, rc)) {
                    if (rpr.name == "w:b" || rpr.name == "w:i" || rpr.name == "w:u") {
                        const auto val = xml_attribute(sv, rpr, "w:val").value_or("true");
                        run_node->set_property("fo:" + std::string(rpr.name.substr(2)), val);
                    } else if (rpr.name == "w:sz") {
                        if (auto sz = xml_attribute(sv, rpr, "w:val")) {
                            run_node->set_property("fo:font-size", *sz);
                        }
                    } else if (rpr.name == "w:rFonts") {
                        if (auto ascii = xml_attribute(sv, rpr, "w:ascii")) {
                            run_node->set_property("fo:font-family", *ascii);
                        }
                    }
                }
            }
        }
        if (!text.empty()) run_node->set_property("text", std::move(text));
        if (has_break) run_node->set_property("has-break", true);
        if (has_tab) run_node->set_property("has-tab", true);
        (void)doc.append(para_id.value(), run_id.value());
        ++stats.modelled_runs;
    }

    (void)doc.append(parent, para_id.value());
    ++stats.modelled_paragraphs;
    return para_id.value();
}

/// 把已通过白名单校验的 w:tbl 建模为 Table → TableRow → TableCell → Paragraph
std::optional<NodeId> model_table(std::string_view sv, const XmlScanResult& scan,
                                  const XmlElementSpan& tbl, Document& doc,
                                  NodeId parent, ImportStats& stats) {
    const auto table_id = doc.create_node(NodeKind::Table);
    if (!table_id) return std::nullopt;
    auto* table_node = doc.node(table_id.value());

    for (const auto& child : xml_direct_children(scan, tbl)) {
        if (child.name == "w:tblPr") {
            for (const auto& p : xml_direct_children(scan, child)) {
                if (p.name == "w:tblStyle") {
                    if (auto v = xml_attribute(sv, p, "w:val")) {
                        table_node->set_property("style:id", *v);
                    }
                } else if (p.name == "w:tblW") {
                    if (auto t = xml_attribute(sv, p, "w:type")) {
                        table_node->set_property("table:width-type", *t);
                    }
                } else if (p.name == "w:jc") {
                    if (auto v = xml_attribute(sv, p, "w:val")) {
                        table_node->set_property("fo:text-align", *v);
                    }
                }
            }
        } else if (child.name == "w:tblGrid") {
            std::size_t columns = 0;
            for (const auto& g : xml_direct_children(scan, child)) {
                if (g.name == "w:gridCol") ++columns;
            }
            table_node->set_property("table:grid-columns",
                                     static_cast<std::int64_t>(columns));
        } else if (child.name == "w:tr") {
            const auto row_id = doc.create_node(NodeKind::TableRow);
            if (!row_id) return std::nullopt;
            auto* row_node = doc.node(row_id.value());

            for (const auto& rc : xml_direct_children(scan, child)) {
                if (rc.name == "w:trPr") {
                    for (const auto& p : xml_direct_children(scan, rc)) {
                        if (p.name == "w:trHeight") {
                            if (auto v = xml_attribute(sv, p, "w:val")) {
                                row_node->set_property("fo:height", *v);
                            }
                        } else if (p.name == "w:tblHeader") {
                            row_node->set_property("table:header-row", true);
                        }
                    }
                    continue;
                }
                if (rc.name != "w:tc") continue;

                const auto cell_id = doc.create_node(NodeKind::TableCell);
                if (!cell_id) return std::nullopt;
                auto* cell_node = doc.node(cell_id.value());
                for (const auto& cc : xml_direct_children(scan, rc)) {
                    if (cc.name == "w:tcPr") {
                        for (const auto& p : xml_direct_children(scan, cc)) {
                            if (p.name == "w:tcW") {
                                if (auto v = xml_attribute(sv, p, "w:w")) {
                                    cell_node->set_property("fo:width", *v);
                                }
                            } else if (p.name == "w:gridSpan") {
                                if (auto v = xml_attribute(sv, p, "w:val")) {
                                    cell_node->set_property("table:column-span", *v);
                                }
                            } else if (p.name == "w:vMerge") {
                                cell_node->set_property(
                                    "table:row-merge",
                                    xml_attribute(sv, p, "w:val").value_or("continue"));
                            }
                        }
                    } else if (cc.name == "w:p") {
                        if (!model_paragraph(sv, scan, cc, doc, cell_id.value(), stats)) {
                            return std::nullopt;
                        }
                    }
                }
                (void)doc.append(row_id.value(), cell_id.value());
                ++stats.modelled_cells;
            }
            (void)doc.append(table_id.value(), row_id.value());
            ++stats.modelled_rows;
        }
    }

    (void)doc.append(parent, table_id.value());
    ++stats.modelled_tables;
    return table_id.value();
}

/// 节属性：子元素必须是白名单内的纯属性元素（不允许未知后代）
bool validate_section(const XmlScanResult& scan, const XmlElementSpan& sect) {
    if (sect.self_closing || !children_in_list(scan, sect, kSectPrChildren)) {
        return false;
    }
    for (const auto& child : xml_direct_children(scan, sect)) {
        if (!xml_direct_children(scan, child).empty()) return false;
    }
    return true;
}

/// 把已通过校验的 w:sectPr 建模为 Section 节点；页眉页脚引用的 r:id 另行收集
std::optional<NodeId> model_section(std::string_view sv, const XmlScanResult& scan,
                                    const XmlElementSpan& sect, Document& doc,
                                    NodeId parent, ImportStats& stats,
                                    std::vector<std::string>& reference_ids) {
    const auto section_id = doc.create_node(NodeKind::Section);
    if (!section_id) return std::nullopt;
    auto* section = doc.node(section_id.value());

    for (const auto& child : xml_direct_children(scan, sect)) {
        if (child.name == "w:headerReference" || child.name == "w:footerReference") {
            const auto rid = xml_attribute(sv, child, "r:id");
            if (!rid) return std::nullopt;
            const std::string kind = child.name == "w:headerReference" ? "header" : "footer";
            const std::string type = xml_attribute(sv, child, "w:type").value_or("default");
            section->set_property("section:" + kind + "-" + type, *rid);
            reference_ids.push_back(*rid);
        } else if (child.name == "w:pgSz") {
            if (auto v = xml_attribute(sv, child, "w:w")) section->set_property("fo:page-width", *v);
            if (auto v = xml_attribute(sv, child, "w:h")) section->set_property("fo:page-height", *v);
            if (auto v = xml_attribute(sv, child, "w:orient")) {
                section->set_property("fo:page-orientation", *v);
            }
        } else if (child.name == "w:pgMar") {
            constexpr std::array<std::pair<std::string_view, std::string_view>, 7> kMargins = {{
                {"w:top", "fo:margin-top"}, {"w:right", "fo:margin-right"},
                {"w:bottom", "fo:margin-bottom"}, {"w:left", "fo:margin-left"},
                {"w:header", "section:header-distance"},
                {"w:footer", "section:footer-distance"}, {"w:gutter", "fo:gutter"}}};
            for (const auto& [attr, key] : kMargins) {
                if (auto v = xml_attribute(sv, child, attr)) {
                    section->set_property(std::string(key), *v);
                }
            }
        } else if (child.name == "w:cols") {
            if (auto v = xml_attribute(sv, child, "w:num")) {
                section->set_property("fo:column-count", *v);
            }
            if (auto v = xml_attribute(sv, child, "w:space")) {
                section->set_property("fo:column-gap", *v);
            }
        } else if (child.name == "w:type") {
            if (auto v = xml_attribute(sv, child, "w:val")) {
                section->set_property("section:type", *v);
            }
        } else if (child.name == "w:docGrid") {
            if (auto v = xml_attribute(sv, child, "w:linePitch")) {
                section->set_property("section:line-pitch", *v);
            }
        } else if (child.name == "w:pgNumType") {
            if (auto v = xml_attribute(sv, child, "w:fmt")) {
                section->set_property("section:page-number-format", *v);
            }
        }
    }

    (void)doc.append(parent, section_id.value());
    ++stats.modelled_sections;
    return section_id.value();
}

/// 把 [cursor, end) 区间登记为一个完整字节锚点
base::Result<void> add_span(DocxImportResult& result, SpanRole role,
                            std::size_t begin, std::size_t end,
                            NodeId node_id, NodeState state) {
    if (end < begin) {
        return Error::make(ErrorCode::Internal, "invalid span bounds");
    }
    DocumentSpan span;
    span.role = role;
    span.begin = begin;
    span.end = end;
    span.node_id = node_id;
    span.state = state;
    const auto index = result.spans.size();
    char suffix[24];
    std::snprintf(suffix, sizeof(suffix), "#span-%04zu", index);
    span.key = std::string(kDocumentXml) + suffix;

    const auto* raw = result.original_document_xml.data() + begin;
    const ByteBuffer bytes{raw, raw + (end - begin)};
    auto added = result.bag.add(PreserveEntry{
        span.key, "docx:" + std::string(kDocumentXml), bytes,
        PreserveBag::fnv1a64(ByteView{bytes.data(), bytes.size()})});
    if (!added) return added.error();
    result.spans.push_back(std::move(span));
    result.stats.covered_bytes += (end - begin);
    return {};
}

base::Result<DocxImportResult> import_xml_bytes(ByteView xml_bytes,
                                                std::vector<std::string>* reference_ids) {
    if (xml_bytes.data == nullptr && xml_bytes.size != 0) {
        return Error::make(ErrorCode::InvalidArgument, "null xml buffer");
    }
    const auto scan = scan_xml_elements(xml_bytes);
    if (!scan) return scan.error();
    const std::string_view sv = base::as_string(xml_bytes);

    const XmlElementSpan* body = nullptr;
    for (const auto& e : scan.value().elements) {
        if (e.name == "w:body" && e.depth == 1 && !e.self_closing) {
            body = &e;
            break;
        }
    }
    if (body == nullptr) {
        return Error::make(ErrorCode::UnsupportedFormat, "missing w:body in document.xml");
    }

    DocxImportResult result;
    result.original_document_xml.assign(
        reinterpret_cast<const Byte*>(xml_bytes.data),
        reinterpret_cast<const Byte*>(xml_bytes.data) + xml_bytes.size);
    result.stats.total_document_xml_bytes = xml_bytes.size;

    const auto children = xml_direct_children(scan.value(), *body);
    std::size_t cursor = 0;
    for (std::size_t i = 0; i < children.size(); ++i) {
        const auto& child = children[i];
        if (child.begin < cursor) {
            return Error::make(ErrorCode::CorruptData, "overlapping xml element spans");
        }
        if (child.begin > cursor) {
            const auto role = (i == 0) ? SpanRole::Prolog : SpanRole::Gap;
            auto r = add_span(result, role, cursor, child.begin, NodeId{0}, NodeState::Preserved);
            if (!r) return r.error();
        }

        NodeId node_id{0};
        NodeState state = NodeState::Preserved;
        std::optional<NodeId> modelled;
        if (child.name == "w:p" && validate_paragraph(scan.value(), child)) {
            modelled = model_paragraph(sv, scan.value(), child, result.document,
                                       result.document.root(), result.stats);
        } else if (child.name == "w:tbl" && validate_table(scan.value(), child)) {
            modelled = model_table(sv, scan.value(), child, result.document,
                                   result.document.root(), result.stats);
        } else if (child.name == "w:sectPr" && validate_section(scan.value(), child)) {
            std::vector<std::string> ids;
            modelled = model_section(sv, scan.value(), child, result.document,
                                     result.document.root(), result.stats, ids);
            if (modelled && reference_ids != nullptr) {
                reference_ids->insert(reference_ids->end(), ids.begin(), ids.end());
            }
        }
        if (modelled) {
            node_id = *modelled;
            state = NodeState::Modelled;
        } else {
            const auto preserved_id = result.document.create_node(
                NodeKind::Unknown, NodeState::Preserved);
            if (!preserved_id) return preserved_id.error();
            const auto* raw = result.original_document_xml.data() + child.begin;
            const ByteBuffer bytes{raw, raw + (child.end - child.begin)};
            auto set = result.document.node(preserved_id.value())->set_preserved(bytes);
            if (!set) return set.error();
            auto attach = result.document.append(result.document.root(), preserved_id.value());
            if (!attach) return attach.error();
            node_id = preserved_id.value();
            ++result.stats.preserved_elements;
        }
        auto r = add_span(result, SpanRole::BodyElement, child.begin, child.end,
                          node_id, state);
        if (!r) return r.error();
        cursor = child.end;
    }

    if (children.empty()) {
        auto r = add_span(result, SpanRole::Prolog, 0, xml_bytes.size,
                          NodeId{0}, NodeState::Preserved);
        if (!r) return r.error();
    } else if (cursor < xml_bytes.size) {
        auto r = add_span(result, SpanRole::Epilog, cursor, xml_bytes.size,
                          NodeId{0}, NodeState::Preserved);
        if (!r) return r.error();
    }

    result.stats.span_count = result.spans.size();
    if (!result.stats.byte_coverage_complete()) {
        return Error::make(ErrorCode::Internal, "span byte coverage incomplete");
    }
    return result;
}

/// 把 .rels 中的相对 Target 归一化为 OPC 部件名；不支持的跳转返回空串
std::string normalize_part_name(std::string_view target) {
    if (target.empty()) return {};
    if (target.front() == '/') return std::string(target.substr(1));
    if (target.find("..") != std::string_view::npos) return {};
    if (target.starts_with("word/")) return std::string(target);
    return "word/" + std::string(target);
}

/// 解析 word/_rels/document.xml.rels，得到 rId → OPC 部件名
std::map<std::string, std::string> parse_relationships(const OpcPackage& pkg) {
    std::map<std::string, std::string> out;
    const auto* part = pkg.part("word/_rels/document.xml.rels");
    if (part == nullptr) return out;
    const ByteView view{part->bytes.data(), part->bytes.size()};
    const auto scan = scan_xml_elements(view);
    if (!scan) return out;
    const std::string_view sv = base::as_string(view);
    for (const auto& e : scan.value().elements) {
        if (e.name != "Relationship") continue;
        const auto id = xml_attribute(sv, e, "Id");
        const auto target = xml_attribute(sv, e, "Target");
        if (id && target) out[*id] = normalize_part_name(*target);
    }
    return out;
}

} // namespace

bool DocxImportResult::is_clean() const noexcept {
    for (const auto& span : spans) {
        if (span.patched_bytes.has_value()) return false;
    }
    return true;
}

base::Result<ByteBuffer> DocxImportResult::rebuild_document_xml() const {
    ByteBuffer out;
    out.reserve(original_document_xml.size());
    std::size_t expected = 0;
    for (const auto& span : spans) {
        if (span.begin != expected || span.end > original_document_xml.size() ||
            span.end < span.begin) {
            return Error::make(ErrorCode::CorruptData, "non-contiguous document spans");
        }
        if (span.patched_bytes.has_value()) {
            out.insert(out.end(), span.patched_bytes->begin(), span.patched_bytes->end());
        } else {
            const auto* raw = original_document_xml.data() + span.begin;
            out.insert(out.end(), raw, raw + (span.end - span.begin));
        }
        expected = span.end;
    }
    if (expected != original_document_xml.size()) {
        return Error::make(ErrorCode::CorruptData, "document spans do not cover original bytes");
    }
    return out;
}

base::Result<DocxImportResult> import_document_xml(ByteView xml_bytes) {
    return import_xml_bytes(xml_bytes, nullptr);
}

base::Result<DocxImportResult> import_docx(ByteView zip_bytes) {
    auto package = default_opc_container().unpack(zip_bytes);
    if (!package) return package.error();
    const auto* doc_part = package.value().part(kDocumentXml);
    if (doc_part == nullptr) {
        return Error::make(ErrorCode::UnsupportedFormat,
                           "missing word/document.xml in OPC package");
    }
    std::vector<std::string> reference_ids;
    auto result = import_xml_bytes(ByteView{doc_part->bytes.data(), doc_part->bytes.size()},
                                   &reference_ids);
    if (!result) return result.error();
    auto& r = result.value();
    r.package = std::move(package.value());

    // 解析节属性中的页眉/页脚引用，得到实际 OPC 部件名
    const auto relationships = parse_relationships(r.package);
    for (const auto& id : reference_ids) {
        const auto it = relationships.find(id);
        if (it != relationships.end() && !it->second.empty()) {
            r.referenced_parts.push_back(it->second);
        }
    }

    // 整包覆盖：document.xml 由 spans 覆盖，其余部件逐部件登记为不透明锚点
    for (const auto* part : r.package.ordered_parts()) {
        if (part->name == kDocumentXml) continue;
        PreserveEntry entry;
        entry.key = part->name + "#whole";
        entry.origin = "docx:" + part->name;
        entry.raw_bytes = part->bytes;
        entry.checksum = PreserveBag::fnv1a64(
            ByteView{part->bytes.data(), part->bytes.size()});
        auto added = r.bag.add(std::move(entry));
        if (!added) return added.error();
        r.opaque_parts.push_back(part->name);
        ++r.stats.opaque_parts;
        r.stats.opaque_part_bytes += part->bytes.size();
    }
    r.stats.total_package_bytes = r.package.total_bytes();
    if (!r.stats.package_coverage_complete()) {
        return Error::make(ErrorCode::Internal, "package byte coverage incomplete");
    }
    if (!r.package.verify_preserved(r.bag)) {
        return Error::make(ErrorCode::Internal, "Preserve Bag not anchored in OPC package");
    }
    return result;
}

} // namespace aster::format
