#pragma once

#include <aster/base/export.hpp>
#include <aster/base/result.hpp>
#include <aster/base/storage.hpp>
#include <aster/base/types.hpp>
#include <aster/format/docx_importer.hpp>
#include <aster/model/document.hpp>

#include <cstddef>
#include <string_view>
#include <unordered_map>

namespace aster::format {

/// 编辑态 docx 封装：将 UDM 修改映射为最小字节补丁，而非整文档重序列化
///
/// 核心保证：
///   1. 只有被编辑节点所在的 span 被标记为脏；其余 span 原样字节写回；
///   2. 脏 span 内部只替换 <w:t> 的文本内容，w:rPr、属性、空白、命名空间等字节全保留；
///   3. 任何超出 v1 局部补丁能力的结构性变更都返回 UnsupportedFormat，绝不静默输出。
class ASTER_API DocxEditor {
public:
    explicit DocxEditor(DocxImportResult imported);

    const model::Document& document() const noexcept { return result_.document; }
    const PreserveBag& bag() const noexcept { return result_.bag; }
    const DocxImportResult& result() const noexcept { return result_; }
    bool is_clean() const noexcept { return result_.is_clean(); }
    std::size_t dirty_span_count() const noexcept;

    /// 按文档顺序（深度优先前序）获取第 index 个 Modelled 段落，含表格单元格内段落
    base::Result<base::NodeId> modelled_paragraph(std::size_t index) const;

    /// 修改指定 Modelled Run 的文本，自动对其所属 span 做局部重序列化
    base::Result<void> set_run_text(base::NodeId run_id, std::string_view new_text);

    /// 修改指定 Modelled 段落的首个 Run 文本（便捷入口）
    base::Result<void> set_paragraph_text(base::NodeId para_id, std::string_view new_text);

    /// 保存为 docx 字节流
    base::Result<base::ByteBuffer> save();

private:
    DocxImportResult result_;
    std::unordered_map<base::NodeId::value_type, std::size_t> node_to_span_;
};

} // namespace aster::format
