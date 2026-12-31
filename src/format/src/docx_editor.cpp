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

/// 序列化一个单元格（含 w:tcPr 与子段落）
base::Result<std::string> serialize_cell_xml(const model::Document& doc, NodeId cell_id) {
    const auto* cell = doc.node(cell_id);
    if (cell == nullptr || cell->kind() != NodeKind::TableCell) {
        return Error::make(ErrorCode::InvalidArgument, "synthetic cell is not a TableCell");
    }
    std::string tcpr;
    if (const auto* v = cell->properties().get_as<std::string>("fo:width")) {
        tcpr += "<w:tcW w:w=\"" + encode_xml_attr(*v) + "\"/>";
    }
    if (const auto* v = cell->properties().get_as<std::string>("table:column-span")) {
        tcpr += "<w:gridSpan w:val=\"" + encode_xml_attr(*v) + "\"/>";
    }
    if (const auto* v = cell->properties().get_as<std::string>("table:row-merge")) {
        tcpr += (*v == "restart") ? "<w:vMerge w:val=\"restart\"/>" : "<w:vMerge/>";
    }
    std::string out = "<w:tc>";
    if (!tcpr.empty()) out += "<w:tcPr>" + tcpr + "</w:tcPr>";
    for (const auto child : cell->children()) {
        const auto* n = doc.node(child);
        if (n == nullptr || n->kind() != NodeKind::Paragraph) continue;
        auto p = serialize_paragraph_xml(doc, child);
        if (!p) return p.error();
        out += p.value();
    }
    out += "</w:tc>";
    return out;
}

/// 序列化一行（含 w:trPr 与子单元格）
base::Result<std::string> serialize_row_xml(const model::Document& doc, NodeId row_id) {
    const auto* row = doc.node(row_id);
    if (row == nullptr || row->kind() != NodeKind::TableRow) {
        return Error::make(ErrorCode::InvalidArgument, "synthetic row is not a TableRow");
    }
    std::string trpr;
    if (const auto* v = row->properties().get_as<std::string>("fo:height")) {
        trpr += "<w:trHeight w:val=\"" + encode_xml_attr(*v) + "\"/>";
    }
    if (row->properties().contains("table:header-row")) trpr += "<w:tblHeader/>";
    std::string out = "<w:tr>";
    if (!trpr.empty()) out += "<w:trPr>" + trpr + "</w:trPr>";
    for (const auto child : row->children()) {
        const auto* n = doc.node(child);
        if (n == nullptr || n->kind() != NodeKind::TableCell) continue;
        auto c = serialize_cell_xml(doc, child);
        if (!c) return c.error();
        out += c.value();
    }
    out += "</w:tr>";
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
base::Result<std::string> cell_property_xml(std::string_view key, std::string_view value) {
    if (key == "fo:width") return "<w:tcW w:w=\"" + encode_xml_attr(value) + "\"/>";
    if (key == "table:column-span") {
        return "<w:gridSpan w:val=\"" + encode_xml_attr(value) + "\"/>";
    }
    if (key == "table:row-merge") {
        return value == "restart" ? std::string{"<w:vMerge w:val=\"restart\"/>"}
                                  : std::string{"<w:vMerge/>"};
    }
    return Error::make(ErrorCode::UnsupportedFormat,
                       "unsupported table cell property: " + std::string(key));
}

std::string_view cell_property_tag(std::string_view key) {
    if (key == "fo:width") return "w:tcW";
    if (key == "table:column-span") return "w:gridSpan";
    if (key == "table:row-merge") return "w:vMerge";
    return {};
}

/// 针对单元格 w:tcPr 的属性补丁（替换已有元素或插入新元素）
base::Result<void> collect_cell_property_patches(std::string_view sv,
                                                 const XmlScanResult& scan,
                                                 const XmlElementSpan& tc,
                                                 const model::DocumentNode& cell,
                                                 std::vector<BytePatch>& patches) {
    const XmlElementSpan* tcpr = nullptr;
    std::vector<XmlElementSpan> tcpr_children;
    for (const auto& c : xml_direct_children(scan, tc)) {
        if (c.name == "w:tcPr") {
            tcpr = &c;
            tcpr_children = xml_direct_children(scan, c);
            break;
        }
    }
    constexpr std::array<std::string_view, 3> kKeys = {
        "fo:width", "table:column-span", "table:row-merge"};
    std::string missing;
    for (const auto key : kKeys) {
        const auto* p = cell.properties().get(key);
        if (p == nullptr) continue;
        const auto value = property_as_string(*p);
        auto elem = cell_property_xml(key, value);
        if (!elem) return elem.error();
        const auto tag = cell_property_tag(key);
        const XmlElementSpan* existing = nullptr;
        for (const auto& c : tcpr_children) {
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
            missing += elem.value();
        }
    }
    if (!missing.empty()) {
        if (tcpr != nullptr) {
            const std::size_t at = tcpr_children.empty() ? tcpr->open_tag_end
                                                         : tcpr_children.back().end;
            patches.push_back(BytePatch{PatchKind::Insert, at, at, missing});
        } else {
            patches.push_back(BytePatch{PatchKind::Insert, tc.open_tag_end,
                                        tc.open_tag_end, "<w:tcPr>" + missing + "</w:tcPr>"});
        }
    }
    return {};
}

/// 单元格内段落结构补丁（增删 w:p），返回是否发生了段落结构变更
base::Result<bool> collect_cell_paragraph_patches(const XmlScanResult& scan,
                                                  const XmlElementSpan& tc,
                                                  const model::Document& doc,
                                                  NodeId cell_id,
                                                  const std::vector<XmlElementSpan>& span_paras,
                                                  std::vector<BytePatch>& patches) {
    const auto* cell = doc.node(cell_id);
    if (cell == nullptr) return Error::make(ErrorCode::NotFound, "cell node missing");
    std::vector<XmlElementSpan> xml_paras;
    for (const auto& c : xml_direct_children(scan, tc)) {
        if (c.name == "w:p") xml_paras.push_back(c);
    }
    std::map<std::size_t, std::size_t> para_index_to_xml;
    for (std::size_t j = 0; j < xml_paras.size(); ++j) {
        for (std::size_t pi = 0; pi < span_paras.size(); ++pi) {
            if (span_paras[pi].begin == xml_paras[j].begin) {
                para_index_to_xml[pi] = j;
                break;
            }
        }
    }
    std::vector<NodeId> udm_paras;
    std::map<std::size_t, NodeId> anchored_paras;
    for (const auto pid : cell->children()) {
        const auto* p = doc.node(pid);
        if (p == nullptr || p->kind() != NodeKind::Paragraph ||
            p->state() != NodeState::Modelled) continue;
        udm_paras.push_back(pid);
        const auto* idx = p->properties().get_as<std::int64_t>("xml:para-index");
        if (idx == nullptr || *idx < 0) continue;
        const auto pi = static_cast<std::size_t>(*idx);
        if (para_index_to_xml.find(pi) == para_index_to_xml.end()) continue;
        if (anchored_paras.find(pi) != anchored_paras.end()) continue;
        anchored_paras[pi] = pid;
    }
    const bool changed = anchored_paras.size() != xml_paras.size() ||
                         anchored_paras.size() != udm_paras.size();
    std::size_t content_start = tc.open_tag_end;
    for (const auto& c : xml_direct_children(scan, tc)) {
        if (c.name == "w:tcPr") content_start = c.end;
    }
    std::size_t last_kept_end = content_start;
    for (const auto pid : udm_paras) {
        const auto* p = doc.node(pid);
        const auto* idx = p->properties().get_as<std::int64_t>("xml:para-index");
        std::size_t pi = 0;
        bool anchored = false;
        if (idx != nullptr && *idx >= 0) {
            pi = static_cast<std::size_t>(*idx);
            if (para_index_to_xml.find(pi) != para_index_to_xml.end() &&
                anchored_paras.find(pi) != anchored_paras.end() &&
                anchored_paras[pi] == pid) {
                anchored = true;
            }
        }
        if (!anchored) {
            auto serialized = serialize_paragraph_xml(doc, pid);
            if (!serialized) return serialized.error();
            patches.push_back(BytePatch{PatchKind::Insert, last_kept_end, last_kept_end,
                                        serialized.value()});
        } else {
            last_kept_end = xml_paras[para_index_to_xml[pi]].end;
        }
    }
    for (std::size_t pi = 0; pi < para_index_to_xml.size(); ++pi) {
        const auto it = para_index_to_xml.find(pi);
        if (it == para_index_to_xml.end()) continue;
        if (anchored_paras.find(pi) == anchored_paras.end()) {
            const auto& p = xml_paras[it->second];
            patches.push_back(BytePatch{PatchKind::Delete, p.begin, p.end, ""});
        }
    }
    return changed;
}

/// 生成表格结构补丁（行/单元格增删与 w:tcPr 属性），返回是否发生了结构变更
base::Result<bool> collect_table_structural_patches(std::string_view sv,
                                                    const XmlScanResult& scan,
                                                    const model::Document& doc,
                                                    NodeId table_id,
                                                    std::vector<BytePatch>& patches) {
    const auto* table = doc.node(table_id);
    if (table == nullptr || table->kind() != NodeKind::Table) {
        return Error::make(ErrorCode::InvalidArgument, "span owner is not a Table");
    }
    std::vector<XmlElementSpan> xml_rows;
    std::vector<XmlElementSpan> span_paras;
    for (const auto& e : scan.elements) {
        if (e.name == "w:tr") xml_rows.push_back(e);
        if (e.name == "w:p") span_paras.push_back(e);
    }
    std::vector<NodeId> udm_rows;
    std::map<std::int64_t, NodeId> anchored_rows;
    for (const auto rid : table->children()) {
        const auto* r = doc.node(rid);
        if (r == nullptr || r->kind() != NodeKind::TableRow ||
            r->state() != NodeState::Modelled) continue;
        udm_rows.push_back(rid);
        if (const auto* idx = r->properties().get_as<std::int64_t>("xml:row-index")) {
            if (*idx >= 0 && static_cast<std::size_t>(*idx) < xml_rows.size()) {
                anchored_rows[*idx] = rid;
            }
        }
    }
    const bool row_changed = anchored_rows.size() != xml_rows.size() ||
                             anchored_rows.size() != udm_rows.size();

    // 内容起始点：跳过 w:tblPr / w:tblGrid，用于整表无保留行时的新行插入
    std::size_t table_content_start = 0;
    for (const auto& e : scan.elements) {
        if (e.depth == 0 && !e.self_closing) {
            table_content_start = e.open_tag_end;
            for (const auto& c : xml_direct_children(scan, e)) {
                if (c.name == "w:tblPr" || c.name == "w:tblGrid") {
                    table_content_start = c.end;
                }
            }
            break;
        }
    }

    bool structural = row_changed;
    std::size_t last_kept_row_end = table_content_start;
    for (const auto rid : udm_rows) {
        const auto* row = doc.node(rid);
        const auto* row_idx = row->properties().get_as<std::int64_t>("xml:row-index");
        if (row_idx == nullptr || *row_idx < 0 ||
            static_cast<std::size_t>(*row_idx) >= xml_rows.size()) {
            auto serialized = serialize_row_xml(doc, rid);
            if (!serialized) return serialized.error();
            patches.push_back(BytePatch{PatchKind::Insert, last_kept_row_end,
                                        last_kept_row_end, serialized.value()});
            continue;
        }
        const auto& xr = xml_rows[static_cast<std::size_t>(*row_idx)];
        const auto udm_cells = row->children();
        std::vector<XmlElementSpan> xml_cells;
        for (const auto& c : xml_direct_children(scan, xr)) {
            if (c.name == "w:tc") xml_cells.push_back(c);
        }
        std::map<std::int64_t, NodeId> anchored_cells;
        std::vector<NodeId> ordered_cells;
        for (const auto cid : udm_cells) {
            const auto* cell = doc.node(cid);
            if (cell == nullptr || cell->kind() != NodeKind::TableCell ||
                cell->state() != NodeState::Modelled) continue;
            ordered_cells.push_back(cid);
            if (const auto* ci = cell->properties().get_as<std::int64_t>("xml:cell-index")) {
                if (*ci >= 0 && static_cast<std::size_t>(*ci) < xml_cells.size()) {
                    anchored_cells[*ci] = cid;
                }
            }
        }
        if (anchored_cells.size() != xml_cells.size() ||
            anchored_cells.size() != ordered_cells.size()) {
            structural = true;
        }
        std::size_t row_content_start = xr.open_tag_end;
        for (const auto& c : xml_direct_children(scan, xr)) {
            if (c.name == "w:trPr") row_content_start = c.end;
        }
        std::size_t last_kept_cell_end = row_content_start;
        for (const auto cid : ordered_cells) {
            const auto* cell = doc.node(cid);
            const auto* ci = cell->properties().get_as<std::int64_t>("xml:cell-index");
            if (ci == nullptr || *ci < 0 || static_cast<std::size_t>(*ci) >= xml_cells.size()) {
                auto serialized = serialize_cell_xml(doc, cid);
                if (!serialized) return serialized.error();
                patches.push_back(BytePatch{PatchKind::Insert, last_kept_cell_end,
                                            last_kept_cell_end, serialized.value()});
                continue;
            }
            const auto& xc = xml_cells[static_cast<std::size_t>(*ci)];
            auto pr = collect_cell_property_patches(sv, scan, xc, *cell, patches);
            if (!pr) return pr.error();
            auto paras_changed = collect_cell_paragraph_patches(
                scan, xc, doc, cid, span_paras, patches);
            if (!paras_changed) return paras_changed.error();
            if (paras_changed.value()) structural = true;
            last_kept_cell_end = xc.end;
        }
        for (std::size_t xi = 0; xi < xml_cells.size(); ++xi) {
            if (anchored_cells.find(static_cast<std::int64_t>(xi)) == anchored_cells.end()) {
                patches.push_back(BytePatch{PatchKind::Delete, xml_cells[xi].begin,
                                            xml_cells[xi].end, ""});
            }
        }
        last_kept_row_end = xr.end;
    }
    for (std::size_t xi = 0; xi < xml_rows.size(); ++xi) {
        if (anchored_rows.find(static_cast<std::int64_t>(xi)) == anchored_rows.end()) {
            patches.push_back(BytePatch{PatchKind::Delete, xml_rows[xi].begin,
                                        xml_rows[xi].end, ""});
        }
    }
    return structural;
}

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
    bool structural_changed = false;
    if (owner->kind() == NodeKind::Table) {
        auto structural = collect_table_structural_patches(
            sv, scan.value(), doc, span.node_id, patches);
        if (!structural) return structural.error();
        structural_changed = structural.value();
    }
    std::vector<std::pair<std::size_t, std::size_t>> deleted_ranges;
    if (structural_changed) {
        for (const auto& p : patches) {
            if (p.kind == PatchKind::Delete) deleted_ranges.emplace_back(p.begin, p.end);
        }
    }
    auto inside_deleted = [&](std::size_t at) {
        return std::any_of(deleted_ranges.begin(), deleted_ranges.end(),
                           [at](const auto& r) { return at >= r.first && at < r.second; });
    };
    for (std::size_t xi = 0; xi < n; ++xi) {
        const auto& xr = xml_runs.value()[xi];
        if (structural_changed && inside_deleted(xr.el.begin)) continue;
        if (!xml_to_udm[xi].has_value()) {
            if (!structural_changed) {
                patches.push_back(BytePatch{PatchKind::Delete, xr.el.begin, xr.el.end, ""});
            }
        } else {
            auto pr = collect_run_patches(sv, xr, *doc.node(udm_runs[xml_to_udm[xi].value()]),
                                          patches);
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
        } else if (!structural_changed) {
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

base::Result<NodeId> DocxEditor::append_paragraph(std::string_view text) {
    std::optional<std::size_t> sect_anchor;
    std::optional<std::size_t> last_doc_span;
    for (std::size_t i = 0; i < result_.spans.size(); ++i) {
        const auto& s = result_.spans[i];
        if (s.role != SpanRole::BodyElement || s.part_name != "word/document.xml") continue;
        last_doc_span = i;
        if (s.state == NodeState::Preserved && !s.synthetic && s.end > s.begin) {
            const auto it = result_.original_part_bytes.find(s.part_name);
            if (it == result_.original_part_bytes.end() || s.end > it->second.size()) continue;
            const std::string_view raw{
                reinterpret_cast<const char*>(it->second.data() + s.begin), s.end - s.begin};
            if (raw.find("<w:sectPr") != std::string_view::npos) sect_anchor = i;
        }
    }
    std::size_t anchor = 0;
    std::size_t at = 0;
    if (sect_anchor) {
        anchor = *sect_anchor;
        at = result_.spans[anchor].begin;
    } else if (last_doc_span) {
        anchor = *last_doc_span + 1;
        at = result_.spans[*last_doc_span].end;
    }
    NodeId parent_id = result_.document.root();
    for (const auto& s : result_.spans) {
        if (s.role != SpanRole::BodyElement || s.node_id.value == 0) continue;
        const auto* node = result_.document.node(s.node_id);
        if (node != nullptr && node->parent().value != 0) {
            parent_id = node->parent();
            break;
        }
    }
    const auto* parent = result_.document.node(parent_id);
    if (parent == nullptr) return Error::make(ErrorCode::NotFound, "paragraph parent missing");

    const auto new_para = result_.document.create_node(NodeKind::Paragraph);
    if (!new_para) return new_para.error();
    const auto new_run = result_.document.create_node(NodeKind::Run);
    if (!new_run) {
        (void)result_.document.erase(new_para.value());
        return new_run.error();
    }
    (void)result_.document.node(new_run.value())->set_property("text", std::string{text});
    (void)result_.document.append(new_para.value(), new_run.value());
    auto inserted = result_.document.insert(parent_id, parent->children().size(), new_para.value());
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
    span.end = at;
    span.part_name = "word/document.xml";
    span.node_id = new_para.value();
    span.state = NodeState::Modelled;
    span.synthetic = true;
    span.key = span.part_name + "#span-synthetic-" + std::to_string(result_.spans.size());
    span.patched_bytes = ByteBuffer{raw, raw + xml.value().size()};
    result_.spans.insert(result_.spans.begin() + static_cast<std::ptrdiff_t>(anchor),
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

base::Result<NodeId> DocxEditor::modelled_table(std::size_t index) const {
    std::vector<NodeId> tables;
    struct Walk {
        static void go(const model::Document& doc, NodeId id, std::vector<NodeId>& out) {
            const auto* n = doc.node(id);
            if (n == nullptr) return;
            if (n->kind() == NodeKind::Table && n->state() == NodeState::Modelled) out.push_back(id);
            for (const auto c : n->children()) go(doc, c, out);
        }
    };
    Walk::go(result_.document, result_.document.root(), tables);
    if (index >= tables.size()) {
        return Error::make(ErrorCode::NotFound, "modelled table index out of range");
    }
    return tables[index];
}

base::Result<NodeId> DocxEditor::row_at(NodeId table_id, std::size_t index) const {
    const auto* table = result_.document.node(table_id);
    if (table == nullptr) return Error::make(ErrorCode::NotFound, "table node not found");
    std::size_t seen = 0;
    for (const auto child : table->children()) {
        const auto* n = result_.document.node(child);
        if (n != nullptr && n->kind() == NodeKind::TableRow) {
            if (seen == index) return child;
            ++seen;
        }
    }
    return Error::make(ErrorCode::NotFound, "row index out of range");
}

base::Result<NodeId> DocxEditor::cell_at(NodeId row_id, std::size_t index) const {
    const auto* row = result_.document.node(row_id);
    if (row == nullptr) return Error::make(ErrorCode::NotFound, "row node not found");
    std::size_t seen = 0;
    for (const auto child : row->children()) {
        const auto* n = result_.document.node(child);
        if (n != nullptr && n->kind() == NodeKind::TableCell) {
            if (seen == index) return child;
            ++seen;
        }
    }
    return Error::make(ErrorCode::NotFound, "cell index out of range");
}

base::Result<NodeId> DocxEditor::insert_row(NodeId table_id, std::size_t row_index,
                                            std::size_t cell_count) {
    const auto* table = result_.document.node(table_id);
    if (table == nullptr) return Error::make(ErrorCode::NotFound, "table node not found");
    if (table->kind() != NodeKind::Table || table->state() != NodeState::Modelled) {
        return Error::make(ErrorCode::PreservedOnly, "table is not modelled");
    }
    const auto span_opt = find_span_owner(result_.document, table_id, node_to_span_);
    if (!span_opt) return Error::make(ErrorCode::PreservedOnly, "table has no modellable span");

    const auto row_id = result_.document.create_node(NodeKind::TableRow);
    if (!row_id) return row_id.error();
    for (std::size_t i = 0; i < cell_count; ++i) {
        const auto cell_id = result_.document.create_node(NodeKind::TableCell);
        if (!cell_id) { (void)result_.document.erase(row_id.value()); return cell_id.error(); }
        const auto para_id = result_.document.create_node(NodeKind::Paragraph);
        if (!para_id) { (void)result_.document.erase(row_id.value()); return para_id.error(); }
        (void)result_.document.append(cell_id.value(), para_id.value());
        (void)result_.document.append(row_id.value(), cell_id.value());
    }
    auto inserted = result_.document.insert(table_id, row_index, row_id.value());
    if (!inserted) {
        (void)result_.document.erase(row_id.value());
        return inserted.error();
    }
    const auto regen = regenerate_span(*span_opt);
    if (!regen) {
        (void)result_.document.erase(row_id.value());
        (void)regenerate_span(*span_opt);
        return regen.error();
    }
    ++result_.stats.modelled_rows;
    result_.stats.modelled_cells += cell_count;
    result_.stats.modelled_paragraphs += cell_count;
    return row_id.value();
}

base::Result<void> DocxEditor::erase_row(NodeId row_id) {
    const auto* row = result_.document.node(row_id);
    if (row == nullptr) return Error::make(ErrorCode::NotFound, "row node not found");
    if (row->kind() != NodeKind::TableRow) {
        return Error::make(ErrorCode::InvalidArgument, "node is not a TableRow");
    }
    const auto span_opt = find_span_owner(result_.document, row_id, node_to_span_);
    if (!span_opt) return Error::make(ErrorCode::PreservedOnly, "row has no modellable span");
    std::size_t cells = 0;
    for (const auto child : row->children()) {
        const auto* n = result_.document.node(child);
        if (n != nullptr && n->kind() == NodeKind::TableCell) ++cells;
    }
    auto erased = result_.document.erase(row_id);
    if (!erased) return erased.error();
    const auto regen = regenerate_span(*span_opt);
    if (!regen) { (void)regenerate_span(*span_opt); return regen.error(); }
    --result_.stats.modelled_rows;
    result_.stats.modelled_cells -= cells;
    result_.stats.modelled_paragraphs -= cells;
    return {};
}

base::Result<NodeId> DocxEditor::insert_cell(NodeId row_id, std::size_t cell_index,
                                             std::string_view text) {
    const auto* row = result_.document.node(row_id);
    if (row == nullptr) return Error::make(ErrorCode::NotFound, "row node not found");
    if (row->kind() != NodeKind::TableRow || row->state() != NodeState::Modelled) {
        return Error::make(ErrorCode::PreservedOnly, "row is not modelled");
    }
    const auto span_opt = find_span_owner(result_.document, row_id, node_to_span_);
    if (!span_opt) return Error::make(ErrorCode::PreservedOnly, "row has no modellable span");
    const auto cell_id = result_.document.create_node(NodeKind::TableCell);
    if (!cell_id) return cell_id.error();
    const auto para_id = result_.document.create_node(NodeKind::Paragraph);
    if (!para_id) { (void)result_.document.erase(cell_id.value()); return para_id.error(); }
    const auto run_id = result_.document.create_node(NodeKind::Run);
    if (!run_id) { (void)result_.document.erase(cell_id.value()); return run_id.error(); }
    (void)result_.document.node(run_id.value())->set_property("text", std::string{text});
    (void)result_.document.append(para_id.value(), run_id.value());
    (void)result_.document.append(cell_id.value(), para_id.value());
    auto inserted = result_.document.insert(row_id, cell_index, cell_id.value());
    if (!inserted) {
        (void)result_.document.erase(cell_id.value());
        return inserted.error();
    }
    const auto regen = regenerate_span(*span_opt);
    if (!regen) {
        (void)result_.document.erase(cell_id.value());
        (void)regenerate_span(*span_opt);
        return regen.error();
    }
    ++result_.stats.modelled_cells;
    ++result_.stats.modelled_paragraphs;
    ++result_.stats.modelled_runs;
    return cell_id.value();
}

base::Result<void> DocxEditor::erase_cell(NodeId cell_id) {
    const auto* cell = result_.document.node(cell_id);
    if (cell == nullptr) return Error::make(ErrorCode::NotFound, "cell node not found");
    if (cell->kind() != NodeKind::TableCell) {
        return Error::make(ErrorCode::InvalidArgument, "node is not a TableCell");
    }
    const auto span_opt = find_span_owner(result_.document, cell_id, node_to_span_);
    if (!span_opt) return Error::make(ErrorCode::PreservedOnly, "cell has no modellable span");
    auto erased = result_.document.erase(cell_id);
    if (!erased) return erased.error();
    const auto regen = regenerate_span(*span_opt);
    if (!regen) { (void)regenerate_span(*span_opt); return regen.error(); }
    --result_.stats.modelled_cells;
    --result_.stats.modelled_paragraphs;
    return {};
}

base::Result<void> DocxEditor::set_cell_property(NodeId cell_id, std::string_view key,
                                                 PropertyValue value) {
    auto* cell = result_.document.node(cell_id);
    if (cell == nullptr) return Error::make(ErrorCode::NotFound, "cell node not found");
    if (cell->kind() != NodeKind::TableCell) {
        return Error::make(ErrorCode::InvalidArgument, "node is not a TableCell");
    }
    const auto value_str = property_as_string(value);
    const auto supported = cell_property_xml(key, value_str);
    if (!supported) return supported.error();
    const auto span_opt = find_span_owner(result_.document, cell_id, node_to_span_);
    if (!span_opt) return Error::make(ErrorCode::PreservedOnly, "cell has no modellable span");
    const auto* old_prop = cell->properties().get(key);
    const bool had = old_prop != nullptr;
    const PropertyValue old_value = had ? *old_prop : PropertyValue{std::string{}};
    cell->set_property(std::string{key}, std::move(value));
    const auto regen = regenerate_span(*span_opt);
    if (!regen) {
        if (had) cell->set_property(std::string{key}, old_value);
        else cell->properties().erase(key);
        (void)regenerate_span(*span_opt);
        return regen.error();
    }
    return {};
}

base::Result<NodeId> DocxEditor::insert_paragraph_in_cell(NodeId cell_id,
                                                          std::size_t paragraph_index,
                                                          std::string_view text) {
    const auto* cell = result_.document.node(cell_id);
    if (cell == nullptr) return Error::make(ErrorCode::NotFound, "cell node not found");
    if (cell->kind() != NodeKind::TableCell || cell->state() != NodeState::Modelled) {
        return Error::make(ErrorCode::PreservedOnly, "cell is not modelled");
    }
    const auto span_opt = find_span_owner(result_.document, cell_id, node_to_span_);
    if (!span_opt) return Error::make(ErrorCode::PreservedOnly, "cell has no modellable span");
    if (paragraph_index > cell->children().size()) {
        return Error::make(ErrorCode::NotFound, "paragraph index out of range");
    }
    const auto new_para = result_.document.create_node(NodeKind::Paragraph);
    if (!new_para) return new_para.error();
    const auto new_run = result_.document.create_node(NodeKind::Run);
    if (!new_run) { (void)result_.document.erase(new_para.value()); return new_run.error(); }
    (void)result_.document.node(new_run.value())->set_property("text", std::string{text});
    (void)result_.document.append(new_para.value(), new_run.value());
    auto inserted = result_.document.insert(cell_id, paragraph_index, new_para.value());
    if (!inserted) {
        (void)result_.document.erase(new_para.value());
        return inserted.error();
    }
    const auto regen = regenerate_span(*span_opt);
    if (!regen) {
        (void)result_.document.erase(new_para.value());
        (void)regenerate_span(*span_opt);
        return regen.error();
    }
    ++result_.stats.modelled_paragraphs;
    ++result_.stats.modelled_runs;
    return new_para.value();
}

base::Result<void> DocxEditor::erase_paragraph_in_cell(NodeId para_id) {
    const auto* para = result_.document.node(para_id);
    if (para == nullptr) return Error::make(ErrorCode::NotFound, "paragraph node not found");
    const auto parent_id = para->parent();
    const auto* parent = result_.document.node(parent_id);
    if (parent == nullptr || parent->kind() != NodeKind::TableCell ||
        parent->state() != NodeState::Modelled) {
        return Error::make(ErrorCode::PreservedOnly, "paragraph is not in a modelled cell");
    }
    std::size_t paragraphs = 0;
    for (const auto child : parent->children()) {
        const auto* n = result_.document.node(child);
        if (n != nullptr && n->kind() == NodeKind::Paragraph) ++paragraphs;
    }
    if (paragraphs <= 1) {
        return Error::make(ErrorCode::UnsupportedFormat,
                           "a table cell must retain at least one paragraph");
    }
    const auto span_opt = find_span_owner(result_.document, para_id, node_to_span_);
    if (!span_opt) return Error::make(ErrorCode::PreservedOnly, "paragraph has no modellable span");
    auto erased = result_.document.erase(para_id);
    if (!erased) return erased.error();
    const auto regen = regenerate_span(*span_opt);
    if (!regen) { (void)regenerate_span(*span_opt); return regen.error(); }
    --result_.stats.modelled_paragraphs;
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

base::Result<ByteBuffer> DocxEditor::save() const {
    return export_docx(result_);
}

} // namespace aster::format
