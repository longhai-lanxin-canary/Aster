#include <aster/model/node.hpp>

#include <utility>

namespace aster::model {

DocumentNode::DocumentNode(NodeId id, NodeKind kind, NodeState state)
    : id_(id), kind_(kind), state_(state) {}

base::Result<void> DocumentNode::set_property(std::string key, PropertyValue value) {
    if (state_ != NodeState::Modelled) {
        return base::Error::make(base::ErrorCode::PreservedOnly,
                                 "cannot edit property on a " + std::string(to_string(state_)) + " node");
    }
    properties_.set(std::move(key), std::move(value));
    return {};
}

base::Result<void> DocumentNode::set_preserved(base::ByteBuffer payload) {
    if (state_ != NodeState::Preserved) {
        return base::Error::make(base::ErrorCode::InvalidArgument,
                                 "set_preserved requires NodeState::Preserved");
    }
    preserved_payload_ = std::move(payload);
    return {};
}

void DocumentNode::append_child(NodeId child) {
    children_.push_back(child);
}

} // namespace aster::model
