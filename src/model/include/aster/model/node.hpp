#pragma once

#include <aster/base/export.hpp>
#include <aster/base/result.hpp>
#include <aster/base/storage.hpp>
#include <aster/base/types.hpp>
#include <aster/model/property.hpp>

#include <string>
#include <vector>

namespace aster::model {

using base::ByteBuffer;
using base::ErrorCode;
using base::NodeId;
using base::Result;

/// 文档节点语义种类（Writer / Calc / Impress 共享同一套节点基础设施）
enum class NodeKind : unsigned char {
    Section,
    Paragraph,
    Run,
    Table,
    TableRow,
    TableCell,
    Frame,
    Drawing,
    Field,
    Sheet,
    Slide,
    Unknown,
    HeaderFooter,  ///< 页眉/页脚部件容器，承载独立的 OPC 部件子树
};

/// 三态保真：与 Preserve Bag 的状态严格对应
enum class NodeState : unsigned char {
    Modelled,   ///< 已建模，可编辑，往返时结构化写出
    Preserved,  ///< 未建模，原样字节保留，只读不可编辑
    Dropped,    ///< 确认可安全丢弃（仅出现在 Fidelity Matrix 中，禁止静默发生）
};

constexpr std::string_view to_string(NodeState state) noexcept {
    switch (state) {
        case NodeState::Modelled:  return "Modelled";
        case NodeState::Preserved: return "Preserved";
        case NodeState::Dropped:   return "Dropped";
    }
    return "Unknown";
}

/// UDM 文档树节点；子节点顺序即文档顺序
class ASTER_API DocumentNode {
public:
    DocumentNode(NodeId id, NodeKind kind, NodeState state = NodeState::Modelled);

    NodeId id() const noexcept { return id_; }
    NodeKind kind() const noexcept { return kind_; }
    NodeState state() const noexcept { return state_; }
    PropertyBag& properties() noexcept { return properties_; }
    const PropertyBag& properties() const noexcept { return properties_; }
    const std::vector<NodeId>& children() const noexcept { return children_; }
    NodeId parent() const noexcept { return parent_; }

    /// Preserved 节点的原始字节载荷；Modelled 节点为空
    const base::ByteBuffer& preserved_payload() const noexcept { return preserved_payload_; }

    /// 仅 Modelled 节点可修改属性；对 Preserved 节点返回 ErrorCode::PreservedOnly
    base::Result<void> set_property(std::string key, PropertyValue value);
    base::Result<void> set_preserved(base::ByteBuffer payload);

    void append_child(NodeId child);
    void insert_child(std::size_t index, NodeId child);
    void erase_child(NodeId child) noexcept;
    void set_parent(NodeId parent) noexcept { parent_ = parent; }

private:
    NodeId id_;
    NodeId parent_{0};
    NodeKind kind_;
    NodeState state_;
    PropertyBag properties_;
    std::vector<NodeId> children_;
    base::ByteBuffer preserved_payload_;
};

} // namespace aster::model
