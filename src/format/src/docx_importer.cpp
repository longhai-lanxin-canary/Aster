#include <aster/format/docx_importer.hpp>
#include <aster/format/xml_scanner.hpp>

#include <algorithm>
#include <array>
#include <cstdio>
#include <optional>
#include <string_view>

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

template <typename Pred>
bool all_children_allowed(const XmlScanResult& scan, const XmlElementSpan& parent, Pred pred) {
    for (const auto& child : xml_direct_children(scan, parent)) {
        if (!pred(child.name)) {
            return false;
        }
    }
    return true;
}

bool is_allowed_ppr_child(std::string_view name) {
    constexpr std::array<std::string_view, 9> kAllowed = {
        "w:pStyle", "w:jc", "w:spacing", "w:ind", "w:rPr",
        "w:keepNext", "w:keepLines", "w:pageBreakBefore", "w:widowControl"};
    return std::find(kAllowed.begin(), kAllowed.end(), name) != kAllowed.end();
}

bool is_allowed_rpr_child(std::string_view name) {
    constexpr std::array<std::string_view, 13> kAllowed = {
        "w:rFonts", "w:b", "w:bCs", "w:i", "w:iCs", "w:u", "w:sz", "w:szCs",
        "w:color", "w:highlight", "w:strike", "w:vertAlign", "w:lang"};
    return std::find(kAllowed.begin(), kAllowed.end(), name) != kAllowed.end();
}

bool is_allowed_run_child(std::string_view name) {
    return name == "w:rPr" || name == "w:t" || name == "w:br" || name == "w:tab";
}

bool is_allowed_para_child(std::string_view name) {
    return name == "w:pPr" || name == "w:r";
}

/// 保守建模 w:p：仅当所有后代都在 v1 白名单内；任一未知元素整段降级为 Preserved
std::optional<NodeId> try_model_paragraph(std::string_view sv,
                                          const XmlScanResult& scan,
                                          const XmlElementSpan& para,
                                          Document& doc,
                                          ImportStats& stats) {
    const auto para_children = xml_direct_children(scan, para);
    if (!all_children_allowed(scan, para, is_allowed_para_child)) {
        return std::nullopt;
    }

    for (const auto& child : para_children) {
        if (child.name == "w:pPr") {
            if (!all_children_allowed(scan, child, is_allowed_ppr_child)) {
                return std::nullopt;
            }
        } else if (child.name == "w:r") {
            if (!all_children_allowed(scan, child, is_allowed_run_child)) {
                return std::nullopt;
            }
            for (const auto& rc : xml_direct_children(scan, child)) {
                if (rc.name == "w:rPr" &&
                    !all_children_allowed(scan, rc, is_allowed_rpr_child)) {
                    return std::nullopt;
                }
            }
        }
    }

    // 全部通过白名单检查，开始建模
    const auto para_id = doc.create_node(NodeKind::Paragraph);
    if (!para_id) {
        return std::nullopt;
    }
    auto* para_node = doc.node(para_id.value());

    for (const auto& child : para_children) {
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
        if (child.name != "w:r") {
            continue;
        }
        const auto run_id = doc.create_node(NodeKind::Run);
        if (!run_id) {
            return std::nullopt;
        }
        auto* run_node = doc.node(run_id.value());

        std::string text;
        bool has_break = false;
        bool has_tab = false;
        for (const auto& rc : xml_direct_children(scan, child)) {
            if (rc.name == "w:t" && !rc.self_closing) {
                // w:t 内只允许文本，取开始标签之后到下一个 '<' 之间的原始字节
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
        if (!text.empty()) {
            run_node->set_property("text", std::move(text));
        }
        if (has_break) {
            run_node->set_property("has-break", true);
        }
        if (has_tab) {
            run_node->set_property("has-tab", true);
        }
        (void)doc.append(para_id.value(), run_id.value());
        ++stats.modelled_runs;
    }

    (void)doc.append(doc.root(), para_id.value());
    ++stats.modelled_paragraphs;
    return para_id.value();
}

/// 把 [cursor, end) 区间登记为一个完整字节锚点
base::Result<void> add_span(DocxImportResult& result,
                            SpanRole role,
                            std::size_t begin,
                            std::size_t end,
                            NodeId node_id,
                            NodeState state) {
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
    if (!added) {
        return added.error();
    }
    result.spans.push_back(std::move(span));
    result.stats.covered_bytes += (end - begin);
    return {};
}

base::Result<DocxImportResult> import_xml_bytes(ByteView xml_bytes) {
    if (xml_bytes.data == nullptr && xml_bytes.size != 0) {
        return Error::make(ErrorCode::InvalidArgument, "null xml buffer");
    }
    const auto scan = scan_xml_elements(xml_bytes);
    if (!scan) {
        return scan.error();
    }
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
        if (auto modelled = try_model_paragraph(sv, scan.value(), child,
                                                result.document, result.stats)) {
            node_id = modelled.value();
            state = NodeState::Modelled;
        } else {
            const auto preserved_id = result.document.create_node(
                NodeKind::Unknown, NodeState::Preserved);
            if (!preserved_id) {
                return preserved_id.error();
            }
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
        // 空正文：整份 document.xml 作为单一 Prolog 锚点原样保留
        auto r = add_span(result, SpanRole::Prolog, 0, xml_bytes.size,
                          NodeId{0}, NodeState::Preserved);
        if (!r) return r.error();
    } else {
        if (cursor < xml_bytes.size) {
            auto r = add_span(result, SpanRole::Epilog, cursor, xml_bytes.size,
                              NodeId{0}, NodeState::Preserved);
            if (!r) return r.error();
        }
    }

    result.stats.span_count = result.spans.size();
    if (!result.stats.byte_coverage_complete()) {
        return Error::make(ErrorCode::Internal, "span byte coverage incomplete");
    }
    return result;
}

} // namespace

bool DocxImportResult::is_clean() const noexcept {
    for (const auto& span : spans) {
        if (span.patched_bytes.has_value()) {
            return false;
        }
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
    return import_xml_bytes(xml_bytes);
}

base::Result<DocxImportResult> import_docx(ByteView zip_bytes) {
    auto package = default_opc_container().unpack(zip_bytes);
    if (!package) {
        return package.error();
    }
    const auto* doc_part = package.value().part(kDocumentXml);
    if (doc_part == nullptr) {
        return Error::make(ErrorCode::UnsupportedFormat,
                           "missing word/document.xml in OPC package");
    }
    auto result = import_xml_bytes(ByteView{doc_part->bytes.data(), doc_part->bytes.size()});
    if (!result) {
        return result.error();
    }
    result.value().package = std::move(package.value());
    if (!result.value().package.verify_preserved(result.value().bag)) {
        return Error::make(ErrorCode::Internal, "Preserve Bag not anchored in OPC package");
    }
    return result;
}

} // namespace aster::format
