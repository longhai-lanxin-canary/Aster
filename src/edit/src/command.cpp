#include <aster/edit/command.hpp>

#include <utility>

namespace aster::edit {

UndoStack::UndoStack(std::size_t max_depth) : max_depth_(max_depth == 0 ? 1 : max_depth) {}

base::Result<void> UndoStack::push_and_execute(std::unique_ptr<ICommand> command) {
    if (command == nullptr) {
        return base::Error::make(base::ErrorCode::InvalidArgument, "null command");
    }
    auto result = command->execute();
    if (!result) {
        return result;
    }
    // 截断 redo 分支
    commands_.resize(cursor_);
    commands_.push_back(std::move(command));
    if (commands_.size() > max_depth_) {
        const auto excess = commands_.size() - max_depth_;
        commands_.erase(commands_.begin(), commands_.begin() + static_cast<std::ptrdiff_t>(excess));
    }
    cursor_ = commands_.size();
    return {};
}

base::Result<void> UndoStack::undo() {
    if (!can_undo()) {
        return base::Error::make(base::ErrorCode::InvalidArgument, "nothing to undo");
    }
    auto result = commands_[cursor_ - 1]->undo();
    if (!result) {
        return result;
    }
    --cursor_;
    return {};
}

base::Result<void> UndoStack::redo() {
    if (!can_redo()) {
        return base::Error::make(base::ErrorCode::InvalidArgument, "nothing to redo");
    }
    auto result = commands_[cursor_]->execute();
    if (!result) {
        return result;
    }
    ++cursor_;
    return {};
}

} // namespace aster::edit
