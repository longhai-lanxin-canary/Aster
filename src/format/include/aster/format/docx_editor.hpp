#pragma once

#include <aster/base/export.hpp>
#include <aster/base/result.hpp>
#include <aster/base/storage.hpp>
#include <aster/base/types.hpp>
#include <aster/format/docx_importer.hpp>
#include <aster/model/document.hpp>
#include <aster/model/property.hpp>

#include <cstddef>
#include <string_view>
#include <unordered_map>

namespace aster::format {

/// 编辑态 docx 封装：将 UDM 修改映射为最小字节补丁，而非整文档重序列化
///
/// 核心保证：
///   1. 只有被编辑节点所在的 span 被标记为脏；其余 span 与 OPC 部件原样字节写回；
///   2. 脏 span 内部只生成精确的字节补丁（替换 <w:t> 文本、更新/插入 w:rPr 属性、
///      插入或删除 <w:r>），其余所有字节逐字节保留；
///   3. 任何超出当前局部补丁能力的操作都返回 UnsupportedFormat / PreservedOnly，绝不静默输出；
///   4. 支持结构性编辑：新增/删除 Run、修改 Run 样式属性，失败时完整回滚 UDM。
class ASTER_API DocxEditor {
public:
    explicit DocxEditor(DocxImportResult imported);

    const model::Document& document() const noexcept { return result_.document; }
    const PreserveBag& bag() const noexcept { return result_.bag; }
    const DocxImportResult& result() const noexcept { return result_; }
    bool is_clean() const noexcept { return result_.is_clean(); }
    std::size_t dirty_span_count() const noexcept;

    /// 按文档顺序（深度优先前序）获取第 index 个 Modelled 段落，含表格单元格与页眉页脚内段落
    base::Result<base::NodeId> modelled_paragraph(std::size_t index) const;

    /// 获取指定段落中第 index 个 Run
    base::Result<base::NodeId> run_at(base::NodeId para_id, std::size_t index) const;

    /// 修改指定 Modelled Run 的文本，自动对其所属 span 做局部重序列化
    base::Result<void> set_run_text(base::NodeId run_id, std::string_view new_text);

    /// 修改指定 Modelled Run 的样式属性（fo:b / fo:i / fo:u / fo:font-size / fo:font-family）
    base::Result<void> set_run_property(base::NodeId run_id, std::string_view key,
                                        model::PropertyValue value);

    /// 在指定 Modelled 段落中插入一个 Run，返回新 Run 节点 ID
    base::Result<base::NodeId> insert_run(base::NodeId para_id, std::size_t index,
                                          std::string_view text);

    /// 在指定 Modelled 段落末尾追加一个 Run，返回新 Run 节点 ID
    base::Result<base::NodeId> append_run(base::NodeId para_id, std::string_view text);

    /// 删除指定 Modelled Run
    base::Result<void> erase_run(base::NodeId run_id);

    /// 在第 index 个 Modelled 顶层段落之前插入一个新段落，返回新段落节点 ID
    base::Result<base::NodeId> insert_paragraph(std::size_t paragraph_index,
                                                std::string_view text);
    /// 在文档末尾追加一个段落（自动置于 w:sectPr 之前），返回新段落节点 ID
    base::Result<base::NodeId> append_paragraph(std::string_view text);

    /// 删除指定 Modelled 顶层段落（含其全部 Run），对应 span 写回空字节
    base::Result<void> erase_paragraph(base::NodeId para_id);

    /// 按文档顺序获取第 index 个 Modelled 表格
    base::Result<base::NodeId> modelled_table(std::size_t index) const;
    /// 获取表格中第 index 个 TableRow
    base::Result<base::NodeId> row_at(base::NodeId table_id, std::size_t index) const;
    /// 获取行中第 index 个 TableCell
    base::Result<base::NodeId> cell_at(base::NodeId row_id, std::size_t index) const;

    /// 在表格第 row_index 行之前插入一行，含 cell_count 个空单元格
    base::Result<base::NodeId> insert_row(base::NodeId table_id, std::size_t row_index,
                                          std::size_t cell_count);
    /// 删除指定表格行
    base::Result<void> erase_row(base::NodeId row_id);
    /// 在行内第 cell_index 个单元格之前插入单元格，含一个 Run
    base::Result<base::NodeId> insert_cell(base::NodeId row_id, std::size_t cell_index,
                                           std::string_view text);
    /// 删除指定单元格
    base::Result<void> erase_cell(base::NodeId cell_id);
    /// 修改单元格属性（table:column-span / table:row-merge / fo:width）
    base::Result<void> set_cell_property(base::NodeId cell_id, std::string_view key,
                                         model::PropertyValue value);
    /// 在单元格内第 paragraph_index 个段落之前插入段落
    base::Result<base::NodeId> insert_paragraph_in_cell(base::NodeId cell_id,
                                                        std::size_t paragraph_index,
                                                        std::string_view text);
    /// 删除单元格内段落（至少保留一个段落以符合 OOXML 规范）
    base::Result<void> erase_paragraph_in_cell(base::NodeId para_id);

    /// 修改指定 Modelled 段落的首个 Run 文本（便捷入口）
    base::Result<void> set_paragraph_text(base::NodeId para_id, std::string_view new_text);

    /// 保存为 docx 字节流
    base::Result<base::ByteBuffer> save() const;

private:
    /// 根据当前 UDM 子树重新生成某个 span 的字节补丁
    base::Result<void> regenerate_span(std::size_t span_index);

    DocxImportResult result_;
    std::unordered_map<base::NodeId::value_type, std::size_t> node_to_span_;
};

} // namespace aster::format
