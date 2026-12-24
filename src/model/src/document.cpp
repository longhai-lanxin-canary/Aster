#include <aster/model/document.hpp>

namespace aster::model {

Document::Document(DocumentId id) : id_(id) {
    root_ = NodeId{next_id_.value++};
    nodes_.emplace(root_.value, std::make_unique<DocumentNode>(root_, NodeKind::Section));
}

base::Result<NodeId> Document::create_node(NodeKind kind, NodeState state) {
    if (next_id_.value == UINT64_MAX) {
        return base::Error::make(base::ErrorCode::Internal, "node id exhausted");
    }
    const NodeId id{next_id_.value++};
    nodes_.emplace(id.value, std::make_unique<DocumentNode>(id, kind, state));
    return id;
}

const DocumentNode* Document::node(NodeId id) const noexcept {
    const auto it = nodes_.find(id.value);
    return it == nodes_.end() ? nullptr : it->second.get();
}

DocumentNode* Document::node(NodeId id) noexcept {
    const auto it = nodes_.find(id.value);
    return it == nodes_.end() ? nullptr : it->second.get();
}

base::Result<void> Document::append(NodeId parent, NodeId child) {
    auto* p = node(parent);
    auto* c = node(child);
    if (p == nullptr || c == nullptr) {
        return base::Error::make(base::ErrorCode::NotFound, "append: invalid node id");
    }
    if (p->state() != NodeState::Modelled) {
        return base::Error::make(base::ErrorCode::PreservedOnly,
                                 "cannot append into a preserved node");
    }
    p->append_child(child);
    c->set_parent(parent);
    return {};
}

Document::StateCounts Document::state_counts() const noexcept {
    StateCounts counts;
    for (const auto& [id, n] : nodes_) {
        switch (n->state()) {
            case NodeState::Modelled:  ++counts.modelled;  break;
            case NodeState::Preserved: ++counts.preserved; break;
            case NodeState::Dropped:   ++counts.dropped;   break;
        }
    }
    return counts;
}

} // namespace aster::model
