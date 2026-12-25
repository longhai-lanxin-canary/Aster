#pragma once

#include <aster/base/export.hpp>
#include <aster/base/result.hpp>
#include <aster/base/storage.hpp>
#include <aster/base/types.hpp>
#include <aster/format/opc_package.hpp>
#include <aster/format/preserve_bag.hpp>
#include <aster/model/document.hpp>

#include <cstddef>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace aster::format {

/// 一个原始字节区间的角色
enum class SpanRole : unsigned char {
    Prolog,       ///< w:body 开始之前（XML 声明、命名空间、节容器开始标签）
    BodyElement,  ///< w:body 的直接子元素（文档内容）
    Gap,          ///< 相邻 body 子元素之间的原始字节（空白、注释等）
    Epilog,       ///< 最后一个 body 子元素之后直至文末
};

/// 某个 OPC 部件 XML 中的精确字节锚点（begin/end 为该部件内的字节偏移）
struct DocumentSpan {
    SpanRole role{SpanRole::Gap};
    std::size_t begin{0};
    std::size_t end{0};
    std::string part_name{"word/document.xml"};  ///< 所属 OPC 部件
    std::string key;                     ///< "<part-name>#span-0000"
    base::NodeId node_id{0};             ///< 对应 UDM 节点（仅 BodyElement 有效）
    model::NodeState state{model::NodeState::Preserved};
    std::optional<base::ByteBuffer> patched_bytes;  ///< 脏 span 的局部重序列化结果
    bool synthetic{false};           ///< 新插入的顶层元素：零长锚点，全部字节来自 patched_bytes
};

/// 导入统计：用于保真度门禁与 Fidelity Matrix 填报
struct ImportStats {
    std::size_t modelled_paragraphs{0};
    std::size_t modelled_runs{0};
    std::size_t modelled_tables{0};
    std::size_t modelled_rows{0};
    std::size_t modelled_cells{0};
    std::size_t modelled_sections{0};
    std::size_t preserved_elements{0};
    std::size_t dropped{0};              ///< 必须为 0：禁止静默丢弃
    std::size_t span_count{0};
    std::size_t covered_bytes{0};
    std::size_t total_document_xml_bytes{0};
    std::size_t modelled_parts{0};       ///< 由 span 锚定的 OPC 部件数（含 document.xml）
    std::size_t covered_part_bytes{0};   ///< 除 document.xml 外建模部件的 span 覆盖字节
    std::size_t total_part_bytes{0};     ///< 除 document.xml 外建模部件的总字节
    std::size_t opaque_parts{0};         ///< 整部件 Preserved 的 OPC 部件数
    std::size_t opaque_part_bytes{0};
    std::size_t total_package_bytes{0};

    bool part_coverage_complete() const noexcept {
        return covered_part_bytes == total_part_bytes;
    }

    bool byte_coverage_complete() const noexcept {
        return dropped == 0 && covered_bytes == total_document_xml_bytes &&
               part_coverage_complete();
    }

    /// 整包字节覆盖：建模部件由 span 覆盖，其余部件逐部件登记为不透明锚点
    bool package_coverage_complete() const noexcept {
        if (!byte_coverage_complete()) return false;
        if (total_package_bytes == 0) return true;  // 仅导入 document.xml 的路径
        return covered_bytes + covered_part_bytes + opaque_part_bytes == total_package_bytes;
    }
};

/// docx 导入结果：UDM + Preserve Bag + 原始字节锚点 + 原始 OPC 包
struct DocxImportResult {
    model::Document document;
    PreserveBag bag;
    OpcPackage package;                       ///< 导入时的原始 OPC 包
    base::ByteBuffer original_document_xml;   ///< word/document.xml 原始字节（便捷别名）
    std::map<std::string, base::ByteBuffer, std::less<>> original_part_bytes;  ///< 每个建模部件的原始字节
    std::vector<DocumentSpan> spans;          ///< 各部件内连续、无重叠、覆盖 100% 原文的锚点
    std::vector<std::string> modelled_parts;  ///< 由 span 锚定的部件名（含 document.xml）
    std::vector<std::string> opaque_parts;    ///< 整部件原样保留的部件名（Preserve Bag 键为 "<name>#whole"）
    std::vector<std::string> referenced_parts;///< sectPr 中 header/footer 引用解析出的部件名
    ImportStats stats;

    /// 是否所有 span 均未发生局部重序列化
    bool is_clean() const noexcept;

    /// 按 span 顺序重建指定部件的 XML：clean span 取原始字节，脏 span 取 patched_bytes
    base::Result<base::ByteBuffer> rebuild_part_xml(std::string_view part_name) const;

    /// 便捷封装：重建 word/document.xml
    base::Result<base::ByteBuffer> rebuild_document_xml() const;
};

/// 导入 docx：解包 OPC → 解析 w:body 顶层元素 → 保守建模 + 其余原样入 Preserve Bag
ASTER_API base::Result<DocxImportResult> import_docx(base::ByteView zip_bytes);

/// 仅导入 document.xml（供单元测试与局部验证使用）
ASTER_API base::Result<DocxImportResult> import_document_xml(base::ByteView xml_bytes);

} // namespace aster::format
