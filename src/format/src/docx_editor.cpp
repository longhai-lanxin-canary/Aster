#include <aster/format/docx_editor.hpp>
#include <aster/format/docx_exporter.hpp>
#include <aster/format/xml_scanner.hpp>

#include <algorithm>
#include <array>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <type_traits>
#include <utility>
#include <variant>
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
using model::PropertyValue;

enum class PatchKind : unsigned char { Replace, Insert, Delete };

struct BytePatch {
    PatchKind kind{PatchKind::Replace};
    std::size_t begin{0};
    std::size_t end{0};
    std::string bytes;
};

struct XmlRun {
    XmlElementSpan el;
    std::optional<XmlElementSpan> rpr;
    std::vector<XmlElementSpan> rpr_children;
    std::vector<XmlElementSpan> t_elements;
    std::size_t text_begin{0};
    std::size_t text_end{0};
    std::string text;
};

// 按 OOXML w:rPr 成分顺序排列，保证新插入的属性元素合法
constexpr std::array<std::pair<std::string_view, std::string_view>, 5> kStyleMap = {{
    {"fo:font-family", "w:rFonts"},
    {"fo:b", "w:b"},
    {"fo:i", "w:i"},
    {"fo:u", "w:u"},
    {"fo:font-size", "w:sz"},
}};

std::string property_as_string(const PropertyValue& v) {
    return std::visit([](const auto& x) -> std::string {
        using T = std::decay_t<decltype(x)>;
        if constexpr (std::is_same_v<T, bool>) return x ? "true" : "false";
        else if constexpr (std::is_same_v<T, std::string>) return x;
        else return std::to_string(x);
    }, v);
}

bool is_truthy(std::string_view v) {
    return v == "true" || v == "1" || v == "on";
}

base::Result<std::string> style_element_xml(std::string_view key, std::string_view value) {
    if (key == "fo:b" || key == "fo:i") {
        const std::string tag = std::string(key.substr(3));
        return is_truthy(value) ? "<w:" + tag + "/>"
                                : "<w:" + tag + " w:val=\"0\"/>";
    }
    if (key == "fo:u") return "<w:u w:val=\"" + encode_xml_attr(value) + "\"/>";
    if (key == "fo:font-size") return "<w:sz w:val=\"" + encode_xml_attr(value) + "\"/>";
    if (key == "fo:font-family") return "<w:rFonts w:ascii=\"" + encode_xml_attr(value) + "\"/>";
    return Error::make(ErrorCode::UnsupportedFormat,
                       "unsupported run style property: " + std::string(key));
}

/// 序列化一个新插入的 Run（仅含白名单属性）
base::Result<std::string> serialize_run(const model::DocumentNode& run) {
    std::string rpr;
    for (const auto& [key, tag] : kStyleMap) {
        (void)tag;
        const auto* p = run.properties().get(key);
        if (p == nullptr) continue;
        auto elem = style_element_xml(key, property_as_string(*p));
        if (!elem) return elem.error();
        rpr += elem.value();
    }
    std::string out = "<w:r>";
    if (!rpr.empty()) out += "<w:rPr>" + rpr + "</w:rPr>";
    const auto* t = run.properties().get_as<std::string>("text");
    out += "<w:t>" + encode_xml_text(t ? *t : "") + "</w:t></w:r>";
    return out;
}

/// 序列化一个合成段落（新插入的顶层 w:p），仅含白名单内的 Run
base::Result<std::string> serialize_paragraph_xml(const model::Document& doc,
                                                  NodeId para_id) {
    const auto* para = doc.node(para_id);
    if (para == nullptr || para->kind() != NodeKind::Paragraph) {
        return Error::make(ErrorCode::InvalidArgument, "synthetic span owner is not a paragraph");
    }
    std::string out = "<w:p>";
    for (const auto child : para->children()) {
        const auto* n = doc.node(child);
        if (n == nullptr || n->kind() != NodeKind::Run) continue;
        auto run = serialize_run(*n);
        if (!run) return run.error();
        out += run.value();
    }
    out += "</w:p>";
    return out;
}

/// 深度优先前序收集 Modelled 子树中的 Run 节点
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

/// 深度优先前序收集全部 Modelled 段落（含表格单元格与页眉页脚内段落）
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

/// 从 span 原始字节中提取全部 w:r 及其文本与 w:rPr 子元素
base::Result<std::vector<XmlRun>> parse_xml_runs(std::string_view sv,
                                                 const XmlScanResult& scan) {
    std::vector<XmlRun> out;
    for (const auto& e : scan.elements) {
        if (e.name != "w:r") continue;
        XmlRun r;
        r.el = e;
        for (const auto& c : xml_direct_children(scan, e)) {
            if (c.name == "w:rPr") {
                r.rpr = c;
                r.rpr_children = xml_direct_children(scan, c);
            } else if (c.name == "w:t" && !c.self_closing) {
                r.t_elements.push_back(c);
            }
        }
        if (r.t_elements.size() > 1) {
            return Error::make(ErrorCode::UnsupportedFormat,
                               "multiple w:t in one run not supported");
        }
        if (!r.t_elements.empty()) {
            const auto& t = r.t_elements[0];
            std::size_t text_end = sv.find('<', t.open_tag_end);
            if (text_end == std::string_view::npos || text_end > t.end) text_end = t.end;
            r.text_begin = t.open_tag_end;
            r.text_end = text_end;
            r.text = decode_xml_text(sv.substr(r.text_begin, text_end - r.text_begin));
        }
        out.push_back(std::move(r));
    }
    return out;
}

/// 为保留的 Run 生成文本与样式属性补丁；未触及的 XML 字节完全不动
base::Result<void> collect_run_patches(std::string_view sv,
                                       const XmlRun& xr,
                                       const model::DocumentNode& udm_run,
                                       std::vector<BytePatch>& patches) {
    const auto* text_prop = udm_run.properties().get_as<std::string>("text");
    const std::string desired = text_prop ? *text_prop : std::string{};
    if (!xr.t_elements.empty()) {
        if (xr.text != desired) {
            patches.push_back(BytePatch{PatchKind::Replace, xr.text_begin, xr.text_end,
                                        encode_xml_text(desired)});
        }
    } else if (!desired.empty()) {
        const std::size_t at = xr.rpr.has_value() ? xr.rpr->end : xr.el.open_tag_end;
        patches.push_back(BytePatch{PatchKind::Insert, at, at,
                                    "<w:t>" + encode_xml_text(desired) + "</w:t>"});
    }

    std::string missing_elements;
    const std::size_t rpr_insert_at = xr.rpr.has_value()
        ? (xr.rpr_children.empty() ? xr.rpr->open_tag_end : xr.rpr_children.back().end)
        : xr.el.open_tag_end;
    for (const auto& [key, tag] : kStyleMap) {
        const auto* p = udm_run.properties().get(key);
        if (p == nullptr) continue;
        auto elem = style_element_xml(key, property_as_string(*p));
        if (!elem) return elem.error();
        const XmlElementSpan* existing = nullptr;
        for (const auto& c : xr.rpr_children) {
            if (c.name == tag) { existing = &c; break; }
        }
        if (existing != nullptr) {
            const std::string_view current = sv.substr(existing->begin,
                                                       existing->end - existing->begin);
            if (current != elem.value()) {
                patches.push_back(BytePatch{PatchKind::Replace, existing->begin,
                                            existing->end, elem.value()});
            }
        } else {
            missing_elements += elem.value();
        }
    }
    if (!missing_elements.empty()) {
        if (xr.rpr.has_value()) {
            patches.push_back(BytePatch{PatchKind::Insert, rpr_insert_at, rpr_insert_at,
                                        missing_elements});
        } else {
            patches.push_back(BytePatch{PatchKind::Insert, xr.el.open_tag_end,
                                        xr.el.open_tag_end,
                                        "<w:rPr>" + missing_elements + "</w:rPr>"});
        }
    }
    return {};
}

/// 当段落没有任何原 Run 时，新 Run 的插入点（跳过 w:pPr / w:tblPr）
std::size_t span_content_start(const XmlScanResult& scan) {
    for (const auto& e : scan.elements) {
        if (e.depth == 0 && !e.self_closing) {
            for (const auto& c : xml_direct_children(scan, e)) {
                if (c.name == "w:pPr" || c.name == "w:tblPr" || c.name == "w:trPr") {
                    return c.end;
                }
            }
            return e.open_tag_end;
        }
    }
    return 0;
}

/// 按 begin 升序应用互不重叠的字节补丁
base::Result<ByteBuffer> apply_patches(std::string_view sv, std::vector<BytePatch>& patches) {
    std::sort(patches.begin(), patches.end(), [](const BytePatch& a, const BytePatch& b) {
        if (a.begin != b.begin) return a.begin < b.begin;
        const int pa = a.kind == PatchKind::Insert ? 0
                     : (a.kind == PatchKind::Delete ? 1 : 2);
        const int pb = b.kind == PatchKind::Insert ? 0
                     : (b.kind == PatchKind::Delete ? 1 : 2);
        return pa < pb;
    });
    ByteBuffer out;
    out.reserve(sv.size());
    const auto* raw = reinterpret_cast<const base::Byte*>(sv.data());
    std::size_t cursor = 0;
    for (const auto& p : patches) {
        if (p.begin < cursor || p.end < p.begin || p.end > sv.size()) {
            return Error::make(ErrorCode::CorruptData, "overlapping or invalid byte patches");
        }
        out.insert(out.end(), raw + cursor, raw + p.begin);
        if (p.kind != PatchKind::Delete) {
            const auto* repl = reinterpret_cast<const base::Byte*>(p.bytes.data());
            out.insert(out.end(), repl, repl + p.bytes.size());
        }
        cursor = p.end;
    }
    out.insert(out.end(), raw + cursor, raw + sv.size());
    return out;
}

/// 从 span 原始字节 + 当前 UDM 子树生成完整字节补丁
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
    if (span.begin > original_xml.size() || span.end > original_xml.size() ||
        span.end < span.begin) {
        return Error::make(ErrorCode::CorruptData, "invalid span bounds");
    }
    const ByteView span_view{original_xml.data() + span.begin, span.end - span.begin};
    const auto scan = scan_xml_elements(span_view);
    if (!scan) return scan.error();
    const std::string_view sv = base::as_string(span_view);
    auto xml_runs = parse_xml_runs(sv, scan.value());
    if (!xml_runs) return xml_runs.error();
    const std::size_t n = xml_runs.value().size();

    std::vector<NodeId> udm_runs;
    bool tree_ok = true;
    collect_runs(doc, span.node_id, udm_runs, tree_ok);
    if (!tree_ok) {
        return Error::make(ErrorCode::PreservedOnly,
                           "modelled span contains a Preserved node");
    }

    // XML 侧：按 (段落序号, 段内 Run 序号) 建立复合锚点键，解决表格多段落同序号冲突
    std::vector<XmlElementSpan> para_elements;
    for (const auto& e : scan.value().elements) {
        if (e.name == "w:p") para_elements.push_back(e);
    }
    std::vector<std::size_t> run_count_in_para(para_elements.size(), 0);
    std::map<std::pair<std::size_t, std::size_t>, std::size_t> key_to_xml;
    for (std::size_t xi = 0; xi < n; ++xi) {
        const auto begin = xml_runs.value()[xi].el.begin;
        for (std::size_t pi = 0; pi < para_elements.size(); ++pi) {
            if (begin >= para_elements[pi].begin && begin < para_elements[pi].end) {
                const auto ri = run_count_in_para[pi]++;
                key_to_xml[{pi, ri}] = xi;
                break;
            }
        }
    }

    // UDM 侧：由 xml:para-index + xml:run-index 精确锚定原 XML 的每个 w:r
    std::vector<std::optional<std::size_t>> xml_to_udm(n);
    std::vector<std::optional<std::size_t>> udm_to_xml(udm_runs.size());
    std::vector<bool> used(n, false);
    for (std::size_t i = 0; i < udm_runs.size(); ++i) {
        const auto* run = doc.node(udm_runs[i]);
        const auto* pi = run->properties().get_as<std::int64_t>("xml:para-index");
        const auto* ri = run->properties().get_as<std::int64_t>("xml:run-index");
        if (pi == nullptr || ri == nullptr || *pi < 0 || *ri < 0) continue;
        const auto found = key_to_xml.find(
            {static_cast<std::size_t>(*pi), static_cast<std::size_t>(*ri)});
        if (found == key_to_xml.end()) continue;
        const auto xi = found->second;
        if (used[xi]) continue;
        used[xi] = true;
        xml_to_udm[xi] = i;
        udm_to_xml[i] = xi;
    }

    std::vector<BytePatch> patches;
    for (std::size_t xi = 0; xi < n; ++xi) {
        if (!xml_to_udm[xi].has_value()) {
            const auto& r = xml_runs.value()[xi].el;
            patches.push_back(BytePatch{PatchKind::Delete, r.begin, r.end, ""});
        } else {
            auto pr = collect_run_patches(
                sv, xml_runs.value()[xi],
                *doc.node(udm_runs[xml_to_udm[xi].value()]), patches);
            if (!pr) return pr.error();
        }
    }

    // 新插入的 Run：按 UDM 顺序合并插入到「前驱保留 Run 的 end」之后
    std::vector<std::string> pending;
    std::size_t insert_at = 0;
    bool has_anchor = false;
    auto flush_pending = [&]() {
        if (pending.empty()) return;
        std::string merged;
        for (const auto& s : pending) merged += s;
        patches.push_back(BytePatch{PatchKind::Insert, insert_at, insert_at, merged});
        pending.clear();
    };
    for (std::size_t i = 0; i < udm_runs.size(); ++i) {
        if (udm_to_xml[i].has_value()) {
            flush_pending();
            insert_at = xml_runs.value()[udm_to_xml[i].value()].el.end;
            has_anchor = true;
        } else {
            auto serialized = serialize_run(*doc.node(udm_runs[i]));
            if (!serialized) return serialized.error();
            if (!has_anchor) {
                insert_at = span_content_start(scan.value());
                has_anchor = true;
            }
            pending.push_back(std::move(serialized.value()));
        }
    }
    flush_pending();

    auto out = apply_patches(sv, patches);
    if (!out) return out.error();
    const auto well_formed = scan_xml_elements(
        ByteView{out.value().data(), out.value().size()});
    if (!well_formed) {
        return Error::make(ErrorCode::CorruptData, "patched span is not well-formed XML");
    }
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

base::Result<NodeId> DocxEditor::run_at(NodeId para_id, std::size_t index) const {
    const auto* para = result_.document.node(para_id);
    if (para == nullptr) return Error::make(ErrorCode::NotFound, "paragraph node not found");
    std::size_t seen = 0;
    for (const auto child : para->children()) {
        const auto* n = result_.document.node(child);
        if (n != nullptr && n->kind() == NodeKind::Run) {
            if (seen == index) return child;
            ++seen;
        }
    }
    return Error::make(ErrorCode::NotFound, "run index out of range");
}

base::Result<void> DocxEditor::regenerate_span(std::size_t span_index) {
    if (span_index >= result_.spans.size()) {
        return Error::make(ErrorCode::Internal, "span index out of range");
    }
    const auto& span = result_.spans[span_index];
    if (span.synthetic) {
        auto xml = serialize_paragraph_xml(result_.document, span.node_id);
        if (!xml) return xml.error();
        const auto* raw = reinterpret_cast<const base::Byte*>(xml.value().data());
        result_.spans[span_index].patched_bytes = ByteBuffer{raw, raw + xml.value().size()};
        return {};
    }
    const auto origin = result_.original_part_bytes.find(span.part_name);
    if (origin == result_.original_part_bytes.end()) {
        return Error::make(ErrorCode::CorruptData, "missing original bytes for span part");
    }
    auto patched = patch_modelled_span(span, origin->second, result_.document);
    if (!patched) return patched.error();
    result_.spans[span_index].patched_bytes = std::move(patched.value());
    return {};
}

namespace {

/// 沿 UDM 父链向上找到承载该节点的 span 索引
std::optional<std::size_t> find_span_owner(
    const model::Document& doc, NodeId id,
    const std::unordered_map<base::NodeId::value_type, std::size_t>& map) {
    auto current = id;
    for (std::size_t depth = 0; depth < 64 && current.value != 0; ++depth) {
        const auto found = map.find(current.value);
        if (found != map.end()) return found->second;
        const auto* parent = doc.node(current);
        if (parent == nullptr) break;
        current = parent->parent();
    }
    return std::nullopt;
}

} // namespace

base::Result<void> DocxEditor::set_run_text(NodeId run_id, std::string_view new_text) {
    auto* run = result_.document.node(run_id);
    if (run == nullptr) return Error::make(ErrorCode::NotFound, "run node not found");
    if (run->kind() != NodeKind::Run) {
        return Error::make(ErrorCode::InvalidArgument, "node is not a Run");
    }
    const auto span_opt = find_span_owner(result_.document, run_id, node_to_span_);
    if (!span_opt) {
        return Error::make(ErrorCode::PreservedOnly,
                           "run belongs to a Preserved or unmodelled body element");
    }
    const auto* old_prop = run->properties().get("text");
    const bool had_text = old_prop != nullptr;
    const PropertyValue old_value = had_text ? *old_prop : PropertyValue{std::string{}};
    run->set_property("text", std::string{new_text});

    const auto regen = regenerate_span(*span_opt);
    if (!regen) {
        if (had_text) run->set_property("text", old_value);
        else run->properties().erase("text");
        (void)regenerate_span(*span_opt);
        return regen.error();
    }
    return {};
}

base::Result<void> DocxEditor::set_run_property(NodeId run_id, std::string_view key,
                                                PropertyValue value) {
    auto* run = result_.document.node(run_id);
    if (run == nullptr) return Error::make(ErrorCode::NotFound, "run node not found");
    if (run->kind() != NodeKind::Run) {
        return Error::make(ErrorCode::InvalidArgument, "node is not a Run");
    }
    const auto supported = style_element_xml(key, property_as_string(value));
    if (!supported) return supported.error();
    const auto span_opt = find_span_owner(result_.document, run_id, node_to_span_);
    if (!span_opt) {
        return Error::make(ErrorCode::PreservedOnly,
                           "run belongs to a Preserved or unmodelled body element");
    }
    const auto* old_prop = run->properties().get(key);
    const bool had_prop = old_prop != nullptr;
    const PropertyValue old_value = had_prop ? *old_prop : PropertyValue{std::string{}};
    run->set_property(std::string{key}, std::move(value));

    const auto regen = regenerate_span(*span_opt);
    if (!regen) {
        if (had_prop) run->set_property(std::string{key}, old_value);
        else run->properties().erase(key);
        (void)regenerate_span(*span_opt);
        return regen.error();
    }
    return {};
}

base::Result<NodeId> DocxEditor::insert_run(NodeId para_id, std::size_t index,
                                            std::string_view text) {
    const auto* para = result_.document.node(para_id);
    if (para == nullptr) return Error::make(ErrorCode::NotFound, "paragraph node not found");
    if (para->kind() != NodeKind::Paragraph || para->state() != NodeState::Modelled) {
        return Error::make(ErrorCode::PreservedOnly, "paragraph is not modelled");
    }
    const auto span_opt = find_span_owner(result_.document, para_id, node_to_span_);
    if (!span_opt) {
        return Error::make(ErrorCode::PreservedOnly,
                           "paragraph belongs to a Preserved or unmodelled body element");
    }
    const auto new_id = result_.document.create_node(NodeKind::Run);
    if (!new_id) return new_id.error();
    (void)result_.document.node(new_id.value())->set_property("text", std::string{text});
    auto inserted = result_.document.insert(para_id, index, new_id.value());
    if (!inserted) {
        (void)result_.document.erase(new_id.value());
        return inserted.error();
    }
    const auto regen = regenerate_span(*span_opt);
    if (!regen) {
        (void)result_.document.erase(new_id.value());
        (void)regenerate_span(*span_opt);
        return regen.error();
    }
    return new_id.value();
}

base::Result<NodeId> DocxEditor::append_run(NodeId para_id, std::string_view text) {
    const auto* para = result_.document.node(para_id);
    if (para == nullptr) return Error::make(ErrorCode::NotFound, "paragraph node not found");
    return insert_run(para_id, para->children().size(), text);
}

base::Result<void> DocxEditor::erase_run(NodeId run_id) {
    auto* run = result_.document.node(run_id);
    if (run == nullptr) return Error::make(ErrorCode::NotFound, "run node not found");
    if (run->kind() != NodeKind::Run) {
        return Error::make(ErrorCode::InvalidArgument, "node is not a Run");
    }
    const auto span_opt = find_span_owner(result_.document, run_id, node_to_span_);
    if (!span_opt) {
        return Error::make(ErrorCode::PreservedOnly,
                           "run belongs to a Preserved or unmodelled body element");
    }
    const auto parent_id = run->parent();
    const auto* parent = result_.document.node(parent_id);
    if (parent == nullptr || parent->state() != NodeState::Modelled) {
        return Error::make(ErrorCode::PreservedOnly, "run parent is not modelled");
    }
    std::size_t index = 0;
    for (const auto child : parent->children()) {
        if (child == run_id) break;
        ++index;
    }
    std::map<std::string, PropertyValue> props;
    for (const auto& [k, v] : run->properties()) props[k] = v;

    auto erased = result_.document.erase(run_id);
    if (!erased) return erased.error();
    const auto regen = regenerate_span(*span_opt);
    if (!regen) {
        const auto restored = result_.document.create_node(NodeKind::Run);
        if (restored) {
            auto* n = result_.document.node(restored.value());
            for (const auto& [k, v] : props) (void)n->set_property(k, v);
            (void)result_.document.insert(parent_id, index, restored.value());
        }
        (void)regenerate_span(*span_opt);
        return regen.error();
    }
    return {};
}

namespace {

/// 插入/删除合成 span 后重建 node → span 索引映射
void rebuild_span_map(
    const std::vector<DocumentSpan>& spans,
    std::unordered_map<base::NodeId::value_type, std::size_t>& map) {
    map.clear();
    for (std::size_t i = 0; i < spans.size(); ++i) {
        const auto& s = spans[i];
        if (s.role == SpanRole::BodyElement && s.state == NodeState::Modelled &&
            s.node_id.value != 0) {
            map[s.node_id.value] = i;
        }
    }
}

} // namespace

base::Result<NodeId> DocxEditor::insert_paragraph(std::size_t paragraph_index,
                                                  std::string_view text) {
    const auto before = modelled_paragraph(paragraph_index);
    if (!before) return before.error();
    std::optional<std::size_t> anchor;
    for (std::size_t i = 0; i < result_.spans.size(); ++i) {
        const auto& s = result_.spans[i];
        if (s.role == SpanRole::BodyElement && s.state == NodeState::Modelled &&
            s.node_id == before.value()) {
            anchor = i;
            break;
        }
    }
    if (!anchor) {
        return Error::make(ErrorCode::UnsupportedFormat,
                           "target paragraph is not a top-level element (e.g. inside a table)");
    }
    const std::string part_name = result_.spans[*anchor].part_name;
    const std::size_t at = result_.spans[*anchor].begin;
    const auto parent_id = result_.document.node(before.value())->parent();
    const auto* parent = result_.document.node(parent_id);
    if (parent == nullptr) return Error::make(ErrorCode::NotFound, "paragraph parent missing");
    std::size_t child_index = 0;
    for (const auto child : parent->children()) {
        if (child == before.value()) break;
        ++child_index;
    }

    const auto new_para = result_.document.create_node(NodeKind::Paragraph);
    if (!new_para) return new_para.error();
    const auto new_run = result_.document.create_node(NodeKind::Run);
    if (!new_run) return new_run.error();
    (void)result_.document.node(new_run.value())->set_property("text", std::string{text});
    (void)result_.document.append(new_para.value(), new_run.value());
    auto inserted = result_.document.insert(parent_id, child_index, new_para.value());
    if (!inserted) {
        (void)result_.document.erase(new_para.value());
        return inserted.error();
    }

    auto xml = serialize_paragraph_xml(result_.document, new_para.value());
    if (!xml) {
        (void)result_.document.erase(new_para.value());
        return xml.error();
    }
    const auto* raw = reinterpret_cast<const base::Byte*>(xml.value().data());
    DocumentSpan span;
    span.role = SpanRole::BodyElement;
    span.begin = at;
    span.end = at;               // 零长锚点：不占用原始字节
    span.part_name = part_name;
    span.node_id = new_para.value();
    span.state = NodeState::Modelled;
    span.synthetic = true;
    span.key = part_name + "#span-synthetic-" + std::to_string(result_.spans.size());
    span.patched_bytes = ByteBuffer{raw, raw + xml.value().size()};
    result_.spans.insert(result_.spans.begin() + static_cast<std::ptrdiff_t>(*anchor),
                         std::move(span));
    rebuild_span_map(result_.spans, node_to_span_);
    result_.stats.span_count = result_.spans.size();
    ++result_.stats.modelled_paragraphs;
    ++result_.stats.modelled_runs;
    return new_para.value();
}

base::Result<void> DocxEditor::erase_paragraph(NodeId para_id) {
    const auto* para = result_.document.node(para_id);
    if (para == nullptr) return Error::make(ErrorCode::NotFound, "paragraph node not found");
    if (para->kind() != NodeKind::Paragraph) {
        return Error::make(ErrorCode::InvalidArgument, "node is not a Paragraph");
    }
    std::optional<std::size_t> target;
    for (std::size_t i = 0; i < result_.spans.size(); ++i) {
        const auto& s = result_.spans[i];
        if (s.role == SpanRole::BodyElement && s.state == NodeState::Modelled &&
            s.node_id == para_id) {
            target = i;
            break;
        }
    }
    if (!target) {
        return Error::make(ErrorCode::UnsupportedFormat,
                           "paragraph is not a top-level element (e.g. inside a table)");
    }
    std::size_t run_count = 0;
    for (const auto child : para->children()) {
        const auto* n = result_.document.node(child);
        if (n != nullptr && n->kind() == NodeKind::Run) ++run_count;
    }
    const bool was_synthetic = result_.spans[*target].synthetic;
    if (was_synthetic) {
        result_.spans.erase(result_.spans.begin() + static_cast<std::ptrdiff_t>(*target));
        --result_.stats.span_count;
    } else {
        result_.spans[*target].patched_bytes = ByteBuffer{};  // 原字节整段不再写回
    }
    auto erased = result_.document.erase(para_id);
    if (!erased) return erased.error();
    rebuild_span_map(result_.spans, node_to_span_);
    --result_.stats.modelled_paragraphs;
    result_.stats.modelled_runs -= run_count;
    return {};
}

base::Result<void> DocxEditor::set_paragraph_text(NodeId para_id, std::string_view new_text) {
    const auto run = run_at(para_id, 0);
    if (!run) {
        return Error::make(ErrorCode::UnsupportedFormat,
                           "paragraph has no runs to patch in v1");
    }
    return set_run_text(run.value(), new_text);
}

base::Result<ByteBuffer> DocxEditor::save() {
    return export_docx(result_);
}

} // namespace aster::format
