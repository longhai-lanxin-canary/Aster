#pragma once

#include <aster/base/export.hpp>
#include <aster/base/result.hpp>
#include <aster/base/storage.hpp>

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace aster::format {

/// 一个 XML 元素在原始字节流中的精确跨度
struct XmlElementSpan {
    std::size_t begin{0};         ///< '<' 的字节偏移
    std::size_t end{0};           ///< 元素结束后的字节偏移（不含）
    std::size_t open_tag_end{0};  ///< 开始标签 '>' 之后的字节偏移
    std::string_view name;        ///< 标签名（保留命名空间前缀，如 "w:p"）
    std::size_t depth{0};         ///< 嵌套深度：根元素为 0，其直接子元素为 1
    bool self_closing{false};
};

/// XML 词法扫描结果：保留原始字节偏移，不做任何规范化
struct XmlScanResult {
    std::vector<XmlElementSpan> elements;  ///< 按 begin 升序排列
};

/// 仅扫描元素边界与嵌套结构，不解析属性与文本内容，不改写任何字节。
/// 目的：为 UDM 节点与 Preserve Bag 提供精确的字节锚点（span anchoring）。
/// 对 malformed XML 返回 ErrorCode::CorruptData；不支持外部实体（离线安全）。
ASTER_API base::Result<XmlScanResult> scan_xml_elements(base::ByteView bytes);

/// 返回指定元素开始标签中的属性值（如 "w:val"）；未找到返回 std::nullopt
ASTER_API std::optional<std::string> xml_attribute(std::string_view document,
                                                   const XmlElementSpan& element,
                                                   std::string_view attr_name);

/// 解码 XML 文本节点中的预定义实体与字符引用；非法实体原样保留
ASTER_API std::string decode_xml_text(std::string_view raw);

/// 编码 XML 文本内容：仅转义 & < >，保留 UTF-8 字节与引号原样
ASTER_API std::string encode_xml_text(std::string_view raw);

/// 编码 XML 属性值：转义 & < > "，用于生成最小属性补丁
ASTER_API std::string encode_xml_attr(std::string_view raw);

/// 返回给定元素的直接子元素跨度（按文档顺序）
ASTER_API std::vector<XmlElementSpan> xml_direct_children(
    const XmlScanResult& scan, const XmlElementSpan& parent);

} // namespace aster::format
