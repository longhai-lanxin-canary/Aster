#pragma once

#include <aster/base/export.hpp>
#include <aster/base/result.hpp>
#include <aster/base/types.hpp>
#include <aster/model/node.hpp>

#include <memory>
#include <unordered_map>

namespace aster::model {

using base::DocumentId;
using base::NodeId;
using base::Result;

/// 统一文档模型（UDM）：Writer / Calc / Impress 的公共语义载体
class ASTER_API Document {
public:
    explicit Document(DocumentId id = DocumentId{1});

    DocumentId id() const noexcept { return id_; }
    NodeId root() const noexcept { return root_; }
    PropertyBag& metadata() noexcept { return metadata_; }
    const PropertyBag& metadata() const noexcept { return metadata_; }

    base::Result<NodeId> create_node(NodeKind kind, NodeState state = NodeState::Modelled);
    const DocumentNode* node(NodeId id) const noexcept;
    DocumentNode* node(NodeId id) noexcept;

    /// 将 child 挂到 parent 末尾，返回操作结果
    base::Result<void> append(NodeId parent, NodeId child);
    /// 将 child 插入 parent 的第 index 个位置，返回操作结果
    base::Result<void> insert(NodeId parent, std::size_t index, NodeId child);
    /// 从树中移除并销毁 child 及其子树；root 不可删除
    base::Result<void> erase(NodeId child);
    std::size_t node_count() const noexcept { return nodes_.size(); }

    /// 统计三态节点数量，供兼容性与保真度测试使用
    struct StateCounts {
        std::size_t modelled{0};
        std::size_t preserved{0};
        std::size_t dropped{0};
    };
    StateCounts state_counts() const noexcept;

private:
    DocumentId id_;
    NodeId root_;
    NodeId next_id_{1};
    PropertyBag metadata_;
    std::unordered_map<NodeId::value_type, std::unique_ptr<DocumentNode>> nodes_;
};

} // namespace aster::model
