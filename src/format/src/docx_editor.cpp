#include <aster/format/docx_editor.hpp>
#include <aster/format/docx_exporter.hpp>
#include <aster/format/xml_scanner.hpp>

#include <algorithm>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace aster::format {
namespace {

using base::ByteBuffer;
using base::ByteView;
using base::Error;
using base::ErrorCode;
using base::NodeId;
using model::NodeKind;
using model::NodeState;

struct TextPatch {
    std::size_t begin{0};
    std::size_t end{0};
    std::string replacement;
};

/// 从一个 Modelled 段落 span 的原始字节出发，仅替换 <w:t> 文本区间。
/// 其余所有字节（含 w:rPr、w:pPr、属性、空白、注释、命名空间）逐字节保留。
base::Result<ByteBuffer> patch_paragraph_span(const DocumentSpan& span,
                                              const ByteBuffer& original_xml,
                                              const model::Document& doc) {
    if (span.role != SpanRole::BodyElement || span.state != NodeState::Modelled) {
        return Error::make(ErrorCode::PreservedOnly, "cannot patch non-modelled span");
    }
    const auto* para_node = doc.node(span.node_id);
    if (para_node == nullptr || para_node->kind() != NodeKind::Paragraph ||
        para_node->state() != NodeState::Modelled) {
        return Error::make(ErrorCode::PreservedOnly, "paragraph is not modelled");
    }

    const ByteView span_view{original_xml.data() + span.begin, span.end - span.begin};
    const auto scan = scan_xml_elements(span_view);
    if (!scan) {
        return scan.error();
    }
    const std::string_view sv = base::as_string(span_view);

    const XmlElementSpan* para_el = nullptr;
    for (const auto& e : scan.value().elements) {
        if (e.depth == 0 && e.name == "w:p") {
            para_el = &e;
            break;
        }
    }
    if (para_el == nullptr || para_el->self_closing) {
        return Error::make(ErrorCode::UnsupportedFormat, "span root is not w:p");
    }

    std::vector<XmlElementSpan> run_elements;
    for (const auto& child : xml_direct_children(scan.value(), *para_el)) {
        if (child.name == "w:r") {
            run_elements.push_back(child);
        }
    }
    std::vector<NodeId> udm_runs;
    for (const auto rid : para_node->children()) {
        const auto* run = doc.node(rid);
        if (run != nullptr && run->kind() == NodeKind::Run) {
            udm_runs.push_back(rid);
        }
    }
    if (run_elements.size() != udm_runs.size()) {
        return Error::make(ErrorCode::UnsupportedFormat,
                           "run count mismatch: structural edit not supported in v1");
    }

    std::vector<TextPatch> patches;
    for (std::size_t i = 0; i < run_elements.size(); ++i) {
        const auto* run_node = doc.node(udm_runs[i]);
        const auto* text_prop = run_node->properties().get_as<std::string>("text");
        const std::string desired = text_prop ? *text_prop : std::string{};

        std::vector<XmlElementSpan> t_elements;
        for (const auto& rc : xml_direct_children(scan.value(), run_elements[i])) {
            if (rc.name == "w:t" && !rc.self_closing) {
                t_elements.push_back(rc);
            }
        }
        if (t_elements.empty()) {
            if (!desired.empty()) {
                return Error::make(ErrorCode::UnsupportedFormat,
                                   "adding new w:t elements is not supported in v1");
            }
            continue;
        }
        if (t_elements.size() > 1) {
            return Error::make(ErrorCode::UnsupportedFormat,
                               "multiple w:t in one run not supported in v1");
        }
        const auto& t = t_elements[0];
        std::size_t text_end = sv.find('<', t.open_tag_end);
        if (text_end == std::string_view::npos || text_end > t.end) {
            text_end = t.end;
        }
        const std::string original = decode_xml_text(
            sv.substr(t.open_tag_end, text_end - t.open_tag_end));
        if (original == desired) {
            continue;
        }
        patches.push_back(TextPatch{t.open_tag_end, text_end, encode_xml_text(desired)});
    }

    std::sort(patches.begin(), patches.end(),
              [](const TextPatch& a, const TextPatch& b) { return a.begin < b.begin; });

    ByteBuffer out;
    out.reserve(span_view.size);
    std::size_t cursor = 0;
    for (const auto& p : patches) {
        if (p.begin < cursor || p.end > span_view.size || p.end < p.begin) {
            return Error::make(ErrorCode::CorruptData, "overlapping text patches");
        }
        const auto* raw = span_view.data;
        out.insert(out.end(), raw + cursor, raw + p.begin);
        const auto* repl = reinterpret_cast<const base::Byte*>(p.replacement.data());
        out.insert(out.end(), repl, repl + p.replacement.size());
        cursor = p.end;
    }
    const auto* raw = span_view.data;
    out.insert(out.end(), raw + cursor, raw + span_view.size);
    return out;
}

} // namespace

DocxEditor::DocxEditor(DocxImportResult imported) : result_(std::move(imported)) {
    for (std::size_t i = 0; i < result_.spans.size(); ++i) {
        const auto& span = result_.spans[i];
        if (span.role == SpanRole::BodyElement && span.state == NodeState::Modelled &&
            span.node_id.value != 0) {
            node_to_span_[span.node_id.value] = i;
        }
    }
}

std::size_t DocxEditor::dirty_span_count() const noexcept {
    std::size_t count = 0;
    for (const auto& span : result_.spans) {
        if (span.patched_bytes.has_value()) {
            ++count;
        }
    }
    return count;
}

base::Result<NodeId> DocxEditor::modelled_paragraph(std::size_t index) const {
    std::size_t seen = 0;
    for (const auto& span : result_.spans) {
        if (span.role == SpanRole::BodyElement && span.state == NodeState::Modelled) {
            if (seen == index) {
                return span.node_id;
            }
            ++seen;
        }
    }
    return Error::make(ErrorCode::NotFound, "modelled paragraph index out of range");
}

base::Result<void> DocxEditor::set_run_text(NodeId run_id, std::string_view new_text) {
    auto* run = result_.document.node(run_id);
    if (run == nullptr) {
        return Error::make(ErrorCode::NotFound, "run node not found");
    }
    if (run->kind() != NodeKind::Run) {
        return Error::make(ErrorCode::InvalidArgument, "node is not a Run");
    }
    const auto para_id = run->parent();
    const auto it = node_to_span_.find(para_id.value);
    if (it == node_to_span_.end()) {
        return Error::make(ErrorCode::PreservedOnly,
                           "run belongs to a Preserved or unmodelled paragraph");
    }
    auto& span = result_.spans[it->second];

    const auto* old_prop = run->properties().get_as<std::string>("text");
    const std::string old_text = old_prop ? *old_prop : std::string{};
    run->set_property("text", std::string{new_text});

    const auto patched = patch_paragraph_span(span, result_.original_document_xml,
                                              result_.document);
    if (!patched) {
        // 回滚 UDM 属性，确保失败后文档状态不变
        run->set_property("text", old_text);
        return patched.error();
    }
    span.patched_bytes = std::move(patched.value());
    return {};
}

base::Result<void> DocxEditor::set_paragraph_text(NodeId para_id, std::string_view new_text) {
    const auto* para = result_.document.node(para_id);
    if (para == nullptr) {
        return Error::make(ErrorCode::NotFound, "paragraph node not found");
    }
    if (para->kind() != NodeKind::Paragraph || para->state() != NodeState::Modelled) {
        return Error::make(ErrorCode::PreservedOnly, "paragraph is not modelled");
    }
    for (const auto rid : para->children()) {
        const auto* run = result_.document.node(rid);
        if (run != nullptr && run->kind() == NodeKind::Run) {
            return set_run_text(rid, new_text);
        }
    }
    return Error::make(ErrorCode::UnsupportedFormat,
                       "paragraph has no runs to patch in v1");
}

base::Result<ByteBuffer> DocxEditor::save() {
    return export_docx(result_);
}

} // namespace aster::format
