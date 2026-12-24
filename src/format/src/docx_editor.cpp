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

/// 深度优先前序收集 Modelled 子树中的 Run 节点（顺序与 XML 文档顺序一致）
void collect_runs(const model::Document& doc, NodeId id,
                  std::vector<NodeId>& out, bool& ok) {
    const auto* node = doc.node(id);
    if (node == nullptr || node->state() != NodeState::Modelled) {
        ok = false;
        return;
    }
    if (node->kind() == NodeKind::Run) {
        out.push_back(id);
        return;
    }
    for (const auto child : node->children()) {
        collect_runs(doc, child, out, ok);
    }
}

/// 深度优先前序收集全部 Modelled 段落（含表格单元格内段落）
void collect_paragraphs(const model::Document& doc, NodeId id,
                        std::vector<NodeId>& out) {
    const auto* node = doc.node(id);
    if (node == nullptr) return;
    if (node->kind() == NodeKind::Paragraph && node->state() == NodeState::Modelled) {
        out.push_back(id);
    }
    for (const auto child : node->children()) {
        collect_paragraphs(doc, child, out);
    }
}

/// 从一个 Modelled span 的原始字节出发，仅替换各 <w:t> 文本区间。
/// 适用于段落 span 与表格 span；其余所有字节逐字节保留。
base::Result<ByteBuffer> patch_modelled_span(const DocumentSpan& span,
                                             const ByteBuffer& original_xml,
                                             const model::Document& doc) {
    if (span.role != SpanRole::BodyElement || span.state != NodeState::Modelled) {
        return Error::make(ErrorCode::PreservedOnly, "cannot patch non-modelled span");
    }
    const auto* owner = doc.node(span.node_id);
    if (owner == nullptr || owner->state() != NodeState::Modelled) {
        return Error::make(ErrorCode::PreservedOnly, "span owner is not modelled");
    }

    const ByteView span_view{original_xml.data() + span.begin, span.end - span.begin};
    const auto scan = scan_xml_elements(span_view);
    if (!scan) return scan.error();
    const std::string_view sv = base::as_string(span_view);

    // XML 侧：span 内全部 w:r，scan.elements 已按 begin 升序
    std::vector<XmlElementSpan> run_elements;
    for (const auto& e : scan.value().elements) {
        if (e.name == "w:r") run_elements.push_back(e);
    }
    // UDM 侧：span 所属节点子树内的全部 Run
    std::vector<NodeId> udm_runs;
    bool tree_ok = true;
    collect_runs(doc, span.node_id, udm_runs, tree_ok);
    if (!tree_ok) {
        return Error::make(ErrorCode::PreservedOnly,
                           "modelled span contains a Preserved node");
    }
    if (run_elements.size() != udm_runs.size()) {
        return Error::make(ErrorCode::UnsupportedFormat,
                           "run count mismatch: structural edit not supported in v1");
    }

    std::vector<TextPatch> patches;
    for (std::size_t i = 0; i < run_elements.size(); ++i) {
        const auto* run_node = doc.node(udm_runs[i]);
        if (run_node == nullptr || run_node->kind() != NodeKind::Run) {
            return Error::make(ErrorCode::CorruptData, "UDM run node missing");
        }
        const auto* text_prop = run_node->properties().get_as<std::string>("text");
        const std::string desired = text_prop ? *text_prop : std::string{};

        std::vector<XmlElementSpan> t_elements;
        for (const auto& rc : xml_direct_children(scan.value(), run_elements[i])) {
            if (rc.name == "w:t" && !rc.self_closing) t_elements.push_back(rc);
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
        if (original == desired) continue;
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
        if (span.patched_bytes.has_value()) ++count;
    }
    return count;
}

base::Result<NodeId> DocxEditor::modelled_paragraph(std::size_t index) const {
    std::vector<NodeId> paragraphs;
    collect_paragraphs(result_.document, result_.document.root(), paragraphs);
    if (index >= paragraphs.size()) {
        return Error::make(ErrorCode::NotFound, "modelled paragraph index out of range");
    }
    return paragraphs[index];
}

base::Result<void> DocxEditor::set_run_text(NodeId run_id, std::string_view new_text) {
    auto* run = result_.document.node(run_id);
    if (run == nullptr) return Error::make(ErrorCode::NotFound, "run node not found");
    if (run->kind() != NodeKind::Run) {
        return Error::make(ErrorCode::InvalidArgument, "node is not a Run");
    }
    // 沿 UDM 父链向上找到承载该 Run 的 body span 所有者
    // （普通段落是 Paragraph，表格内段落则上溯到 Table）
    const auto it = [&]() {
        auto current = run->parent();
        for (std::size_t depth = 0; depth < 64 && current.value != 0; ++depth) {
            const auto found = node_to_span_.find(current.value);
            if (found != node_to_span_.end()) return found;
            const auto* parent = result_.document.node(current);
            if (parent == nullptr) break;
            current = parent->parent();
        }
        return node_to_span_.end();
    }();
    if (it == node_to_span_.end()) {
        return Error::make(ErrorCode::PreservedOnly,
                           "run belongs to a Preserved or unmodelled body element");
    }
    auto& span = result_.spans[it->second];

    const auto* old_prop = run->properties().get_as<std::string>("text");
    const std::string old_text = old_prop ? *old_prop : std::string{};
    run->set_property("text", std::string{new_text});

    const auto origin = result_.original_part_bytes.find(span.part_name);
    if (origin == result_.original_part_bytes.end()) {
        run->set_property("text", old_text);
        return Error::make(ErrorCode::CorruptData, "missing original bytes for span part");
    }
    const auto patched = patch_modelled_span(span, origin->second, result_.document);
    if (!patched) {
        run->set_property("text", old_text);  // 回滚，保证失败后状态不变
        return patched.error();
    }
    span.patched_bytes = std::move(patched.value());
    return {};
}

base::Result<void> DocxEditor::set_paragraph_text(NodeId para_id, std::string_view new_text) {
    const auto* para = result_.document.node(para_id);
    if (para == nullptr) return Error::make(ErrorCode::NotFound, "paragraph node not found");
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
