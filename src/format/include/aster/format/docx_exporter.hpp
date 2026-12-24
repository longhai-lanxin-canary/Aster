#pragma once

#include <aster/base/export.hpp>
#include <aster/base/result.hpp>
#include <aster/base/storage.hpp>
#include <aster/format/docx_importer.hpp>

namespace aster::format {

/// 从导入结果重建 docx 字节流。
/// clean 路径：document.xml 按原始 span 逐字节还原，其余 OPC 部件原样写回；
/// 因此「打开—不改—保存」的 document.xml 字节级等价率应为 100%。
/// 脏路径（已编辑的 Modelled 节点）在 v1 明确返回 UnsupportedFormat，
/// 绝不静默输出可能损坏的文档。
ASTER_API base::Result<base::ByteBuffer> export_docx_clean(const DocxImportResult& imported);

/// 通用导出：clean span 原样写回，脏 span 使用 patched_bytes 局部重序列化结果；
/// 导出前会重新校验 Preserve Bag 中每个 span 锚点均原样存在于新 OPC 部件中。
ASTER_API base::Result<base::ByteBuffer> export_docx(const DocxImportResult& imported);

} // namespace aster::format
