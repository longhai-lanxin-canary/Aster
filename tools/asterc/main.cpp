#include <aster/base/logging.hpp>
#include <aster/base/storage.hpp>
#include <aster/edit/command.hpp>
#include <aster/font/font_stack.hpp>
#include <aster/formula/engine.hpp>
#include <aster/format/codec.hpp>
#include <aster/format/docx_editor.hpp>
#include <aster/format/docx_exporter.hpp>
#include <aster/format/docx_importer.hpp>
#include <aster/format/opc_package.hpp>
#include <aster/format/preserve_bag.hpp>
#include <aster/layout/engine.hpp>
#include <aster/model/document.hpp>
#include <aster/platform/offline_guard.hpp>
#include <aster/render/display_list.hpp>

#include <algorithm>
#include <cstdio>
#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

constexpr std::string_view kVersion = "0.1.0-foundation";

void print_help() {
    std::printf(
        "asterc — Aster Office 无头命令行工具 (离线)\n"
        "版本: %.*s\n\n"
        "用法:\n"
        "  asterc --version         显示版本\n"
        "  asterc --help            显示帮助\n"
        "  asterc offline-check               安装离线守卫并报告状态\n"
        "  asterc info                        运行核心模块自检\n"
        "  asterc opc-inspect <file.docx>     解包并列出 OPC 部件\n"
        "  asterc opc-roundtrip <file.docx> [out.docx]\n"
        "                                     解包→重打包并逐部件字节级校验\n"
        "  asterc docx-import <file.docx>     导入 UDM + Preserve Bag 并报告三态统计\n"
        "  asterc docx-roundtrip <file.docx> [out.docx]\n"
        "                                     导入→clean 导出→逐部件字节级校验\n"
        "  asterc docx-set-text <file.docx> <para-index> <new-text> <out.docx>\n"
        "                                     按文档顺序修改第 N 个 Modelled 段落文本\n"
        "                                     （含表格单元格与页眉页脚内段落）并局部重序列化\n"
        "  asterc docx-insert-run <file.docx> <para-index> <run-index> <text> <out.docx>\n"
        "  asterc docx-erase-run <file.docx> <para-index> <run-index> <out.docx>\n"
        "  asterc docx-set-run-style <file.docx> <para-index> <run-index> <key> <value> <out.docx>\n"
        "                                     Run-level editing: insert/delete a Run or change a Run style\n"
        "                                     Style keys: fo:b / fo:i / fo:u / fo:font-size / fo:font-family\n"
        "  asterc docx-insert-paragraph <file.docx> <para-index> <text> <out.docx>\n"
        "  asterc docx-erase-paragraph <file.docx> <para-index> <out.docx>\n"
        "                                     Paragraph-level editing: insert before / delete a\n"
        "                                     top-level Modelled paragraph\n"
        "  asterc docx-table-edit <file.docx> <table-index> <op> [args...] <out.docx>\n"
        "                                     Table-level structural editing:\n"
        "                                       insert-row <row-index> <cell-count>\n"
        "                                       erase-row <row-index>\n"
        "                                       insert-cell <row-index> <cell-index> <text>\n"
        "                                       erase-cell <row-index> <cell-index>\n"
        "                                       set-cell-span <row-index> <cell-index> <span>\n"
        "                                       insert-cell-paragraph <row-index> <cell-index> <para-index> <text>\n"
        "                                       erase-cell-paragraph <row-index> <cell-index> <para-index>\n",
        static_cast<int>(kVersion.size()), kVersion.data());
}

bool read_file(std::string_view path, aster::base::ByteBuffer& out) {
    std::ifstream in{std::string{path}, std::ios::binary};
    if (!in) {
        return false;
    }
    out.clear();
    char c = 0;
    while (in.get(c)) {
        out.push_back(static_cast<aster::base::Byte>(c));
    }
    return in.eof();
}

bool write_file(std::string_view path, aster::base::ByteView bytes) {
    std::ofstream out{std::string{path}, std::ios::binary};
    if (!out) {
        return false;
    }
    out.write(reinterpret_cast<const char*>(bytes.data),
              static_cast<std::streamsize>(bytes.size));
    return out.good();
}

int opc_inspect(std::string_view path) {
    aster::platform::install_offline_guard();
    aster::base::ByteBuffer bytes;
    if (!read_file(path, bytes)) {
        std::fprintf(stderr, "无法读取文件: %.*s\n", static_cast<int>(path.size()), path.data());
        return 1;
    }
    const auto pkg = aster::format::default_opc_container().unpack(
        aster::base::ByteView{bytes.data(), bytes.size()});
    if (!pkg) {
        std::fprintf(stderr, "OPC 解包失败: %s\n", pkg.error().message.c_str());
        return 1;
    }
    std::printf("OPC 部件数: %zu, 解压总字节: %zu\n",
                pkg.value().part_count(), pkg.value().total_bytes());
    std::printf("%-48s %10s %6s %-18s\n", "PART", "BYTES", "METHOD", "FNV1A64");
    for (const auto* part : pkg.value().ordered_parts()) {
        const auto hash = aster::format::PreserveBag::fnv1a64(
            aster::base::ByteView{part->bytes.data(), part->bytes.size()});
        std::printf("%-48s %10zu %6u %016llx\n",
                    part->name.c_str(), part->bytes.size(),
                    static_cast<unsigned>(part->compression_method),
                    static_cast<unsigned long long>(hash));
    }
    return 0;
}

int opc_roundtrip(std::string_view path, std::string_view output) {
    aster::platform::install_offline_guard();
    aster::base::ByteBuffer bytes;
    if (!read_file(path, bytes)) {
        std::fprintf(stderr, "无法读取文件: %.*s\n", static_cast<int>(path.size()), path.data());
        return 1;
    }
    const auto& container = aster::format::default_opc_container();
    const auto original = container.unpack(aster::base::ByteView{bytes.data(), bytes.size()});
    if (!original) {
        std::fprintf(stderr, "OPC 解包失败: %s\n", original.error().message.c_str());
        return 1;
    }
    const auto packed = container.pack(original.value());
    if (!packed) {
        std::fprintf(stderr, "OPC 重打包失败: %s\n", packed.error().message.c_str());
        return 1;
    }
    if (!output.empty() && !write_file(output,
            aster::base::ByteView{packed.value().data(), packed.value().size()})) {
        std::fprintf(stderr, "无法写出文件: %.*s\n", static_cast<int>(output.size()), output.data());
        return 1;
    }
    const auto roundtripped = container.unpack(
        aster::base::ByteView{packed.value().data(), packed.value().size()});
    if (!roundtripped) {
        std::fprintf(stderr, "重打包后解包失败: %s\n", roundtripped.error().message.c_str());
        return 1;
    }

    std::size_t equal = 0;
    std::size_t doc_xml_equivalent = 0;
    std::size_t doc_xml_total = 0;
    for (const auto* a : original.value().ordered_parts()) {
        const auto* b = roundtripped.value().part(a->name);
        const bool same = b != nullptr && a->bytes == b->bytes;
        if (same) {
            ++equal;
        } else {
            std::printf("  差异: %s (%zu -> %zu 字节)\n",
                        a->name.c_str(), a->bytes.size(), b ? b->bytes.size() : 0);
        }
        if (a->name == "word/document.xml") {
            ++doc_xml_total;
            if (same) {
                ++doc_xml_equivalent;
            }
        }
    }
    const bool ok = equal == original.value().part_count() &&
                    roundtripped.value().part_count() == original.value().part_count();
    std::printf("OPC 往返: %zu/%zu 部件字节级等价, document.xml %zu/%zu, %s\n",
                equal, original.value().part_count(),
                doc_xml_equivalent, doc_xml_total, ok ? "PASS" : "FAIL");
    return ok ? 0 : 1;
}

int docx_import(std::string_view path) {
    aster::platform::install_offline_guard();
    aster::base::ByteBuffer bytes;
    if (!read_file(path, bytes)) {
        std::fprintf(stderr, "无法读取文件: %.*s\n", static_cast<int>(path.size()), path.data());
        return 1;
    }
    const auto imported = aster::format::import_docx(
        aster::base::ByteView{bytes.data(), bytes.size()});
    if (!imported) {
        std::fprintf(stderr, "docx 导入失败: %s\n", imported.error().message.c_str());
        return 1;
    }
    const auto& r = imported.value();
    const auto counts = r.document.state_counts();
    std::printf("docx-import: %.*s\n", static_cast<int>(path.size()), path.data());
    std::printf("  UDM nodes      : modelled=%zu preserved=%zu dropped=%zu\n",
                counts.modelled, counts.preserved, counts.dropped);
    std::printf("  Modelled       : paragraphs=%zu runs=%zu tables=%zu rows=%zu cells=%zu sections=%zu\n",
                r.stats.modelled_paragraphs, r.stats.modelled_runs,
                r.stats.modelled_tables, r.stats.modelled_rows, r.stats.modelled_cells,
                r.stats.modelled_sections);
    std::printf("  Preserved      : elements=%zu opaque-parts=%zu\n",
                r.stats.preserved_elements, r.stats.opaque_parts);
    std::size_t resolved_refs = 0;
    for (const auto& name : r.referenced_parts) {
        if (r.package.contains(name)) ++resolved_refs;
    }
    std::printf("  Section refs   : %zu referenced, %zu resolved\n",
                r.referenced_parts.size(), resolved_refs);
    std::printf("  Modelled parts : %zu (%s)\n", r.stats.modelled_parts,
                r.stats.part_coverage_complete() ? "all anchored" : "INCOMPLETE");
    for (const auto& name : r.modelled_parts) {
        std::printf("      - %s\n", name.c_str());
    }
    std::printf("  Spans          : %zu (coverage %zu/%zu bytes, %s)\n",
                r.stats.span_count, r.stats.covered_bytes,
                r.stats.total_document_xml_bytes,
                r.stats.byte_coverage_complete() ? "complete" : "INCOMPLETE");
    std::printf("  Other parts    : spans %zu/%zu bytes, opaque %zu bytes\n",
                r.stats.covered_part_bytes, r.stats.total_part_bytes,
                r.stats.opaque_part_bytes);
    std::printf("  Package        : coverage %zu/%zu bytes, %s\n",
                r.stats.covered_bytes + r.stats.covered_part_bytes +
                r.stats.opaque_part_bytes,
                r.stats.total_package_bytes,
                r.stats.package_coverage_complete() ? "complete" : "INCOMPLETE");
    std::printf("  Preserve Bag   : entries=%zu bytes=%zu integrity=%s\n",
                r.bag.entry_count(), r.bag.total_bytes(),
                r.bag.verify_integrity() ? "ok" : "FAILED");
    std::printf("  OPC verify     : %s\n",
                r.package.verify_preserved(r.bag) ? "pass" : "FAILED");
    return r.stats.package_coverage_complete() && r.bag.verify_integrity() &&
                   r.package.verify_preserved(r.bag) &&
                   resolved_refs == r.referenced_parts.size() &&
                   counts.dropped == r.stats.dropped
               ? 0 : 1;
}

int docx_roundtrip(std::string_view path, std::string_view output) {
    aster::platform::install_offline_guard();
    aster::base::ByteBuffer bytes;
    if (!read_file(path, bytes)) {
        std::fprintf(stderr, "无法读取文件: %.*s\n", static_cast<int>(path.size()), path.data());
        return 1;
    }
    const auto& container = aster::format::default_opc_container();
    const auto imported = aster::format::import_docx(
        aster::base::ByteView{bytes.data(), bytes.size()});
    if (!imported) {
        std::fprintf(stderr, "docx 导入失败: %s\n", imported.error().message.c_str());
        return 1;
    }
    const auto exported = aster::format::export_docx_clean(imported.value());
    if (!exported) {
        std::fprintf(stderr, "docx clean 导出失败: %s\n", exported.error().message.c_str());
        return 1;
    }
    if (!output.empty() && !write_file(output,
            aster::base::ByteView{exported.value().data(), exported.value().size()})) {
        std::fprintf(stderr, "无法写出文件: %.*s\n", static_cast<int>(output.size()), output.data());
        return 1;
    }
    const auto out_pkg = container.unpack(
        aster::base::ByteView{exported.value().data(), exported.value().size()});
    if (!out_pkg) {
        std::fprintf(stderr, "导出后解包失败: %s\n", out_pkg.error().message.c_str());
        return 1;
    }

    const auto& in_pkg = imported.value().package;
    std::size_t equal = 0;
    for (const auto* a : in_pkg.ordered_parts()) {
        const auto* b = out_pkg.value().part(a->name);
        if (b != nullptr && a->bytes == b->bytes) {
            ++equal;
        } else {
            std::printf("  差异: %s (%zu -> %zu 字节)\n",
                        a->name.c_str(), a->bytes.size(), b ? b->bytes.size() : 0);
        }
    }
    const auto* doc_before = in_pkg.part("word/document.xml");
    const auto* doc_after = out_pkg.value().part("word/document.xml");
    const bool doc_eq = doc_before != nullptr && doc_after != nullptr &&
                        doc_before->bytes == doc_after->bytes;
    const bool ok = equal == in_pkg.part_count() &&
                    out_pkg.value().part_count() == in_pkg.part_count() && doc_eq &&
                    out_pkg.value().verify_preserved(imported.value().bag);
    const auto& s = imported.value().stats;
    std::printf("docx-roundtrip: paragraphs=%zu runs=%zu tables=%zu preserved=%zu dropped=%zu\n",
                s.modelled_paragraphs, s.modelled_runs, s.modelled_tables,
                s.preserved_elements, s.dropped);
    std::printf("  document.xml   : %s (%zu bytes)\n", doc_eq ? "字节级等价" : "差异",
                doc_before ? doc_before->bytes.size() : 0);
    std::printf("  OPC 往返       : %zu/%zu 部件字节级等价, %s\n",
                equal, in_pkg.part_count(), ok ? "PASS" : "FAIL");
    return ok ? 0 : 1;
}

int docx_set_text(std::string_view path, std::size_t para_index,
                  std::string_view new_text, std::string_view output) {
    aster::platform::install_offline_guard();
    aster::base::ByteBuffer bytes;
    if (!read_file(path, bytes)) {
        std::fprintf(stderr, "无法读取文件: %.*s\n", static_cast<int>(path.size()), path.data());
        return 1;
    }
    auto imported = aster::format::import_docx(
        aster::base::ByteView{bytes.data(), bytes.size()});
    if (!imported) {
        std::fprintf(stderr, "docx 导入失败: %s\n", imported.error().message.c_str());
        return 1;
    }
    aster::format::DocxEditor editor{std::move(imported.value())};
    const auto para = editor.modelled_paragraph(para_index);
    if (!para) {
        std::fprintf(stderr, "找不到第 %zu 个 Modelled 段落: %s\n",
                     para_index, para.error().message.c_str());
        return 1;
    }
    const auto set = editor.set_paragraph_text(para.value(), new_text);
    if (!set) {
        std::fprintf(stderr, "局部编辑失败: %s\n", set.error().message.c_str());
        return 1;
    }
    const auto saved = editor.save();
    if (!saved) {
        std::fprintf(stderr, "保存失败: %s\n", saved.error().message.c_str());
        return 1;
    }
    if (!write_file(output,
            aster::base::ByteView{saved.value().data(), saved.value().size()})) {
        std::fprintf(stderr, "无法写出文件: %.*s\n", static_cast<int>(output.size()), output.data());
        return 1;
    }
    const auto out_pkg = aster::format::default_opc_container().unpack(
        aster::base::ByteView{saved.value().data(), saved.value().size()});
    if (!out_pkg) {
        std::fprintf(stderr, "导出后解包失败: %s\n", out_pkg.error().message.c_str());
        return 1;
    }
    const auto& in_pkg = editor.result().package;
    std::vector<std::string> dirty_parts;
    for (const auto& s : editor.result().spans) {
        if (s.patched_bytes.has_value() &&
            std::find(dirty_parts.begin(), dirty_parts.end(), s.part_name) ==
                dirty_parts.end()) {
            dirty_parts.push_back(s.part_name);
        }
    }
    std::size_t unchanged = 0;
    std::size_t verified_changes = 0;
    for (const auto* a : in_pkg.ordered_parts()) {
        const auto* b = out_pkg.value().part(a->name);
        const bool dirty = std::find(dirty_parts.begin(), dirty_parts.end(), a->name) !=
                           dirty_parts.end();
        if (dirty) {
            if (b != nullptr && a->bytes != b->bytes) ++verified_changes;
        } else if (b != nullptr && a->bytes == b->bytes) {
            ++unchanged;
        }
    }
    const auto* doc_before = in_pkg.part("word/document.xml");
    const auto* doc_after = out_pkg.value().part("word/document.xml");
    std::printf("docx-set-text: %.*s -> %.*s\n",
                static_cast<int>(path.size()), path.data(),
                static_cast<int>(output.size()), output.data());
    std::printf("  paragraph index  : %zu (node_id=%llu)\n",
                para_index, static_cast<unsigned long long>(para.value().value));
    std::printf("  dirty spans      : %zu / %zu\n",
                editor.dirty_span_count(), editor.result().spans.size());
    for (const auto& s : editor.result().spans) {
        if (s.patched_bytes.has_value()) {
            std::printf("  dirty span part  : %s\n", s.part_name.c_str());
        }
    }
    std::printf("  document.xml     : %zu -> %zu bytes\n",
                doc_before ? doc_before->bytes.size() : 0,
                doc_after ? doc_after->bytes.size() : 0);
    std::printf("  未改动部件       : %zu/%zu 字节级等价\n",
                unchanged, in_pkg.part_count() - dirty_parts.size());
    std::printf("  脏部件           : %zu/%zu 已确认变化\n",
                verified_changes, dirty_parts.size());
    // 幂等编辑（如重复设置同一样式）允许脏部件字节不变，只强制未触及部件逐字节等价
    return unchanged == in_pkg.part_count() - dirty_parts.size() ? 0 : 1;
}

bool parse_index(const char* text, std::size_t& out) {
    char* end = nullptr;
    const auto value = std::strtoul(text, &end, 10);
    if (end == text || *end != '\0') return false;
    out = static_cast<std::size_t>(value);
    return true;
}

/// 结构性编辑：插入 / 删除 Run，或修改 Run 样式属性
int docx_run_edit(std::string_view path, std::size_t para_index,
                  std::size_t run_index, std::string_view op,
                  std::string_view arg1, std::string_view arg2,
                  std::string_view output) {
    aster::platform::install_offline_guard();
    aster::base::ByteBuffer bytes;
    if (!read_file(path, bytes)) {
        std::fprintf(stderr, "无法读取文件: %.*s\n", static_cast<int>(path.size()), path.data());
        return 1;
    }
    auto imported = aster::format::import_docx(
        aster::base::ByteView{bytes.data(), bytes.size()});
    if (!imported) {
        std::fprintf(stderr, "docx 导入失败: %s\n", imported.error().message.c_str());
        return 1;
    }
    aster::format::DocxEditor editor{std::move(imported.value())};
    const auto para = editor.modelled_paragraph(para_index);
    if (!para) {
        std::fprintf(stderr, "找不到第 %zu 个 Modelled 段落: %s\n",
                     para_index, para.error().message.c_str());
        return 1;
    }
    if (op != "insert" && op != "insert-paragraph" && op != "erase-paragraph") {
        const auto run = editor.run_at(para.value(), run_index);
        if (!run) {
            std::fprintf(stderr, "找不到第 %zu 个 Run: %s\n",
                         run_index, run.error().message.c_str());
            return 1;
        }
        if (op == "erase") {
            const auto res = editor.erase_run(run.value());
            if (!res) {
                std::fprintf(stderr, "删除 Run 失败: %s\n", res.error().message.c_str());
                return 1;
            }
        } else if (op == "style") {
            aster::model::PropertyValue pv{std::string{arg2}};
            if (arg1 == "fo:b" || arg1 == "fo:i") {
                pv = (arg2 == "true" || arg2 == "1" || arg2 == "on");
            }
            const auto res = editor.set_run_property(run.value(), arg1, std::move(pv));
            if (!res) {
                std::fprintf(stderr, "修改 Run 样式失败: %s\n", res.error().message.c_str());
                return 1;
            }
        }
    } else if (op == "insert-paragraph") {
        const auto inserted = editor.insert_paragraph(para_index, arg1);
        if (!inserted) {
            std::fprintf(stderr, "insert-paragraph failed: %s\n",
                         inserted.error().message.c_str());
            return 1;
        }
    } else if (op == "erase-paragraph") {
        const auto erased = editor.erase_paragraph(para.value());
        if (!erased) {
            std::fprintf(stderr, "erase-paragraph failed: %s\n",
                         erased.error().message.c_str());
            return 1;
        }
    } else {
        const auto inserted = editor.insert_run(para.value(), run_index, arg1);
        if (!inserted) {
            std::fprintf(stderr, "插入 Run 失败: %s\n", inserted.error().message.c_str());
            return 1;
        }
    }

    const auto saved = editor.save();
    if (!saved) {
        std::fprintf(stderr, "保存失败: %s\n", saved.error().message.c_str());
        return 1;
    }
    if (!write_file(output,
            aster::base::ByteView{saved.value().data(), saved.value().size()})) {
        std::fprintf(stderr, "无法写出文件: %.*s\n",
                     static_cast<int>(output.size()), output.data());
        return 1;
    }
    const auto out_pkg = aster::format::default_opc_container().unpack(
        aster::base::ByteView{saved.value().data(), saved.value().size()});
    if (!out_pkg) return 1;

    std::vector<std::string> dirty_parts;
    for (const auto& s : editor.result().spans) {
        if (s.patched_bytes.has_value() &&
            std::find(dirty_parts.begin(), dirty_parts.end(), s.part_name) ==
                dirty_parts.end()) {
            dirty_parts.push_back(s.part_name);
        }
    }
    std::size_t unchanged = 0;
    std::size_t verified_changes = 0;
    for (const auto* a : editor.result().package.ordered_parts()) {
        const auto* b = out_pkg.value().part(a->name);
        const bool dirty = std::find(dirty_parts.begin(), dirty_parts.end(), a->name) !=
                           dirty_parts.end();
        if (dirty) {
            if (b != nullptr && a->bytes != b->bytes) ++verified_changes;
        } else if (b != nullptr && a->bytes == b->bytes) {
            ++unchanged;
        }
    }
    std::printf("docx-run-edit (%.*s): %.*s -> %.*s\n",
                static_cast<int>(op.size()), op.data(),
                static_cast<int>(path.size()), path.data(),
                static_cast<int>(output.size()), output.data());
    std::printf("  paragraph/run   : %zu / %zu\n", para_index, run_index);
    std::printf("  dirty spans     : %zu / %zu\n",
                editor.dirty_span_count(), editor.result().spans.size());
    for (const auto& name : dirty_parts) {
        std::printf("  dirty part      : %s\n", name.c_str());
    }
    std::printf("  未改动部件       : %zu/%zu 字节级等价\n",
                unchanged, editor.result().package.part_count() - dirty_parts.size());
    std::printf("  脏部件           : %zu/%zu 已确认变化\n",
                verified_changes, dirty_parts.size());
    // 幂等编辑允许脏部件字节不变，只强制未触及部件逐字节等价
    return unchanged == editor.result().package.part_count() - dirty_parts.size() ? 0 : 1;
}

/// Table-level structural editing: insert/erase rows and cells, set column span
int docx_table_edit(std::string_view path, std::size_t table_index,
                    std::string_view op, const std::vector<std::string>& args,
                    std::string_view output) {
    aster::platform::install_offline_guard();
    aster::base::ByteBuffer bytes;
    if (!read_file(path, bytes)) {
        std::fprintf(stderr, "无法读取文件: %.*s\n", static_cast<int>(path.size()), path.data());
        return 1;
    }
    auto imported = aster::format::import_docx(
        aster::base::ByteView{bytes.data(), bytes.size()});
    if (!imported) {
        std::fprintf(stderr, "docx 导入失败: %s\n", imported.error().message.c_str());
        return 1;
    }
    aster::format::DocxEditor editor{std::move(imported.value())};
    const auto table = editor.modelled_table(table_index);
    if (!table) {
        std::fprintf(stderr, "找不到第 %zu 个 Modelled 表格: %s\n",
                     table_index, table.error().message.c_str());
        return 1;
    }
    std::size_t ri = 0;
    if (!args.empty() && !parse_index(args[0].c_str(), ri)) {
        std::fprintf(stderr, "invalid row index: %s\n", args[0].c_str());
        return 2;
    }
    std::size_t ci = 0;
    if (args.size() > 1 && op != "insert-row" && !parse_index(args[1].c_str(), ci)) {
        std::fprintf(stderr, "invalid cell index: %s\n", args[1].c_str());
        return 2;
    }
    aster::base::Result<void> result;
    if (op == "insert-row") {
        std::size_t count = 0;
        if (args.size() < 2 || !parse_index(args[1].c_str(), count)) {
            std::fprintf(stderr, "usage: insert-row <row-index> <cell-count>\n");
            return 2;
        }
        auto r = editor.insert_row(table.value(), ri, count);
        if (!r) { std::fprintf(stderr, "insert-row failed: %s\n", r.error().message.c_str()); return 1; }
    } else if (op == "erase-row") {
        const auto row = editor.row_at(table.value(), ri);
        if (!row) { std::fprintf(stderr, "row not found: %s\n", row.error().message.c_str()); return 1; }
        result = editor.erase_row(row.value());
    } else if (op == "insert-cell") {
        if (args.size() < 3) { std::fprintf(stderr, "usage: insert-cell <row-index> <cell-index> <text>\n"); return 2; }
        const auto row = editor.row_at(table.value(), ri);
        if (!row) { std::fprintf(stderr, "row not found: %s\n", row.error().message.c_str()); return 1; }
        auto c = editor.insert_cell(row.value(), ci, args[2]);
        if (!c) { std::fprintf(stderr, "insert-cell failed: %s\n", c.error().message.c_str()); return 1; }
    } else if (op == "erase-cell") {
        const auto row = editor.row_at(table.value(), ri);
        if (!row) { std::fprintf(stderr, "row not found: %s\n", row.error().message.c_str()); return 1; }
        const auto cell = editor.cell_at(row.value(), ci);
        if (!cell) { std::fprintf(stderr, "cell not found: %s\n", cell.error().message.c_str()); return 1; }
        result = editor.erase_cell(cell.value());
    } else if (op == "set-cell-span") {
        if (args.size() < 3) { std::fprintf(stderr, "usage: set-cell-span <row-index> <cell-index> <span>\n"); return 2; }
        const auto row = editor.row_at(table.value(), ri);
        if (!row) { std::fprintf(stderr, "row not found: %s\n", row.error().message.c_str()); return 1; }
        const auto cell = editor.cell_at(row.value(), ci);
        if (!cell) { std::fprintf(stderr, "cell not found: %s\n", cell.error().message.c_str()); return 1; }
        result = editor.set_cell_property(cell.value(), "table:column-span",
                                          aster::model::PropertyValue{args[2]});
    } else if (op == "insert-cell-paragraph" || op == "erase-cell-paragraph") {
        const std::size_t need = op == "insert-cell-paragraph" ? 4 : 3;
        if (args.size() < need) {
            std::fprintf(stderr, "usage: %.*s <row-index> <cell-index> <para-index> [text]\n",
                         static_cast<int>(op.size()), op.data());
            return 2;
        }
        std::size_t pi = 0;
        if (!parse_index(args[2].c_str(), pi)) {
            std::fprintf(stderr, "invalid paragraph index: %s\n", args[2].c_str());
            return 2;
        }
        const auto row = editor.row_at(table.value(), ri);
        if (!row) { std::fprintf(stderr, "row not found: %s\n", row.error().message.c_str()); return 1; }
        const auto cell = editor.cell_at(row.value(), ci);
        if (!cell) { std::fprintf(stderr, "cell not found: %s\n", cell.error().message.c_str()); return 1; }
        if (op == "insert-cell-paragraph") {
            auto p = editor.insert_paragraph_in_cell(cell.value(), pi, args[3]);
            if (!p) { std::fprintf(stderr, "insert-cell-paragraph failed: %s\n", p.error().message.c_str()); return 1; }
        } else {
            std::size_t seen = 0;
            aster::base::NodeId target{0};
            for (const auto child : editor.document().node(cell.value())->children()) {
                const auto* n = editor.document().node(child);
                if (n != nullptr && n->kind() == aster::model::NodeKind::Paragraph) {
                    if (seen == pi) { target = child; break; }
                    ++seen;
                }
            }
            if (target.value == 0) {
                std::fprintf(stderr, "paragraph index out of range\n");
                return 1;
            }
            result = editor.erase_paragraph_in_cell(target);
        }
    } else {
        std::fprintf(stderr, "unknown table op: %.*s\n",
                     static_cast<int>(op.size()), op.data());
        return 2;
    }
    if (!result) {
        std::fprintf(stderr, "table edit failed: %s\n", result.error().message.c_str());
        return 1;
    }
    const auto saved = editor.save();
    if (!saved) {
        std::fprintf(stderr, "保存失败: %s\n", saved.error().message.c_str());
        return 1;
    }
    if (!write_file(output,
            aster::base::ByteView{saved.value().data(), saved.value().size()})) {
        std::fprintf(stderr, "无法写出文件: %.*s\n",
                     static_cast<int>(output.size()), output.data());
        return 1;
    }
    const auto out_pkg = aster::format::default_opc_container().unpack(
        aster::base::ByteView{saved.value().data(), saved.value().size()});
    if (!out_pkg) return 1;
    std::vector<std::string> dirty_parts;
    for (const auto& s : editor.result().spans) {
        if (s.patched_bytes.has_value() &&
            std::find(dirty_parts.begin(), dirty_parts.end(), s.part_name) == dirty_parts.end()) {
            dirty_parts.push_back(s.part_name);
        }
    }
    std::size_t unchanged = 0;
    for (const auto* a : editor.result().package.ordered_parts()) {
        const auto* b = out_pkg.value().part(a->name);
        const bool dirty = std::find(dirty_parts.begin(), dirty_parts.end(), a->name) !=
                           dirty_parts.end();
        if (!dirty && b != nullptr && a->bytes == b->bytes) ++unchanged;
    }
    std::printf("docx-table-edit (%.*s): table %zu -> %.*s\n",
                static_cast<int>(op.size()), op.data(), table_index,
                static_cast<int>(output.size()), output.data());
    std::printf("  dirty spans     : %zu / %zu\n",
                editor.dirty_span_count(), editor.result().spans.size());
    for (const auto& name : dirty_parts) std::printf("  dirty part      : %s\n", name.c_str());
    std::printf("  未改动部件       : %zu/%zu 字节级等价\n",
                unchanged, editor.result().package.part_count() - dirty_parts.size());
    return unchanged == editor.result().package.part_count() - dirty_parts.size() ? 0 : 1;
}

int offline_check() {
    const auto status = aster::platform::install_offline_guard();
    const bool ok = status == aster::platform::OfflineGuardStatus::Installed ||
                    status == aster::platform::OfflineGuardStatus::ViolationDetected;
    std::printf("[offline-check] guard status = %d, probe = %s, violations = %zu\n",
                static_cast<int>(status),
                aster::platform::probe_offline_guard() ? "pass" : "inactive",
                aster::platform::violation_count());
    return ok ? 0 : 1;
}

int info() {
    aster::platform::install_offline_guard();

    aster::model::Document doc;
    const auto para = doc.create_node(aster::model::NodeKind::Paragraph);
    const auto preserved = doc.create_node(aster::model::NodeKind::Unknown,
                                           aster::model::NodeState::Preserved);
    if (!para || !preserved) {
        std::fprintf(stderr, "core self-check failed: create_node\n");
        return 1;
    }
    (void)doc.append(doc.root(), para.value());
    (void)doc.append(doc.root(), preserved.value());
    (void)doc.node(para.value())->set_property("fo:font-size", std::int64_t{1050});

    aster::format::PreserveBag bag;
    const std::string raw = "<w:customXml w:uri=\"urn:example\">raw</w:customXml>";
    const auto bytes = aster::base::as_bytes(raw);
    (void)bag.add({"word/document.xml#fragment-1", "docx:word/document.xml",
                   aster::base::ByteBuffer{bytes.begin(), bytes.end()}, 0});
    (void)doc.node(preserved.value())->set_preserved(
        aster::base::ByteBuffer{bytes.begin(), bytes.end()});

    const auto counts = doc.state_counts();
    aster::formula::FormulaError err = aster::formula::FormulaError::None;
    const auto value = aster::formula::evaluate_numeric("12/4", &err);

    std::printf("asterc %.*s\n", static_cast<int>(kVersion.size()), kVersion.data());
    std::printf("  UDM nodes       : modelled=%zu preserved=%zu dropped=%zu\n",
                counts.modelled, counts.preserved, counts.dropped);
    std::printf("  Preserve Bag    : entries=%zu bytes=%zu integrity=%s\n",
                bag.entry_count(), bag.total_bytes(),
                bag.verify_integrity() ? "ok" : "FAILED");
    std::printf("  Formula 12/4    : %s\n",
                value ? aster::formula::format_excel_number(value.value()).c_str()
                      : "ERROR");
    std::printf("  Offline guard   : %s\n",
                aster::platform::probe_offline_guard() ? "active" : "inactive");
    return bag.verify_integrity() && value ? 0 : 1;
}

} // namespace

int main(int argc, char* argv[]) {
    if (argc < 2) {
        print_help();
        return 0;
    }
    const std::string_view cmd{argv[1]};
    if (cmd == "--version" || cmd == "-v") {
        std::printf("%.*s\n", static_cast<int>(kVersion.size()), kVersion.data());
        return 0;
    }
    if (cmd == "--help" || cmd == "-h") {
        print_help();
        return 0;
    }
    if (cmd == "offline-check") {
        return offline_check();
    }
    if (cmd == "info") {
        return info();
    }
    if (cmd == "opc-inspect") {
        return argc >= 3 ? opc_inspect(argv[2]) : (print_help(), 2);
    }
    if (cmd == "opc-roundtrip") {
        return argc >= 3 ? opc_roundtrip(argv[2], argc >= 4 ? argv[3] : "")
                         : (print_help(), 2);
    }
    if (cmd == "docx-import") {
        return argc >= 3 ? docx_import(argv[2]) : (print_help(), 2);
    }
    if (cmd == "docx-roundtrip") {
        return argc >= 3 ? docx_roundtrip(argv[2], argc >= 4 ? argv[3] : "")
                         : (print_help(), 2);
    }
    if (cmd == "docx-set-text") {
        if (argc < 6) { print_help(); return 2; }
        std::size_t index = 0;
        if (!parse_index(argv[3], index)) {
            std::fprintf(stderr, "invalid paragraph index: %s\n", argv[3]);
            return 2;
        }
        return docx_set_text(argv[2], index, argv[4], argv[5]);
    }
    if (cmd == "docx-insert-run") {
        if (argc < 7) { print_help(); return 2; }
        std::size_t pi = 0, ri = 0;
        if (!parse_index(argv[3], pi) || !parse_index(argv[4], ri)) {
            std::fprintf(stderr, "invalid paragraph/run index\n");
            return 2;
        }
        return docx_run_edit(argv[2], pi, ri, "insert", argv[5], "", argv[6]);
    }
    if (cmd == "docx-erase-run") {
        if (argc < 6) { print_help(); return 2; }
        std::size_t pi = 0, ri = 0;
        if (!parse_index(argv[3], pi) || !parse_index(argv[4], ri)) {
            std::fprintf(stderr, "invalid paragraph/run index\n");
            return 2;
        }
        return docx_run_edit(argv[2], pi, ri, "erase", "", "", argv[5]);
    }
    if (cmd == "docx-set-run-style") {
        if (argc < 8) { print_help(); return 2; }
        std::size_t pi = 0, ri = 0;
        if (!parse_index(argv[3], pi) || !parse_index(argv[4], ri)) {
            std::fprintf(stderr, "invalid paragraph/run index\n");
            return 2;
        }
        return docx_run_edit(argv[2], pi, ri, "style", argv[5], argv[6], argv[7]);
    }
    if (cmd == "docx-insert-paragraph") {
        if (argc < 6) { print_help(); return 2; }
        std::size_t pi = 0;
        if (!parse_index(argv[3], pi)) {
            std::fprintf(stderr, "invalid paragraph index\n");
            return 2;
        }
        return docx_run_edit(argv[2], pi, 0, "insert-paragraph", argv[4], "", argv[5]);
    }
    if (cmd == "docx-erase-paragraph") {
        if (argc < 5) { print_help(); return 2; }
        std::size_t pi = 0;
        if (!parse_index(argv[3], pi)) {
            std::fprintf(stderr, "invalid paragraph index\n");
            return 2;
        }
        return docx_run_edit(argv[2], pi, 0, "erase-paragraph", "", "", argv[4]);
    }
    if (cmd == "docx-table-edit") {
        if (argc < 7) { print_help(); return 2; }
        std::size_t ti = 0;
        if (!parse_index(argv[3], ti)) {
            std::fprintf(stderr, "invalid table index: %s\n", argv[3]);
            return 2;
        }
        std::vector<std::string> args;
        for (int i = 5; i < argc - 1; ++i) args.emplace_back(argv[i]);
        return docx_table_edit(argv[2], ti, argv[4], args, argv[argc - 1]);
    }
    std::fprintf(stderr, "unknown command: %.*s (use --help)\n",
                 static_cast<int>(cmd.size()), cmd.data());
    return 2;
}
