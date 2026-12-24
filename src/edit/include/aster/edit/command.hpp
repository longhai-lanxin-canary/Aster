#pragma once

#include <aster/base/export.hpp>
#include <aster/base/result.hpp>

#include <memory>
#include <string>
#include <vector>

namespace aster::edit {

/// 命令模式：所有编辑操作（输入、格式、删改）均通过 Command 记录，统一撤销/重做
class ICommand {
public:
    virtual ~ICommand() = default;
    virtual std::string_view label() const noexcept = 0;
    virtual base::Result<void> execute() = 0;
    virtual base::Result<void> undo() = 0;
};

class ASTER_API UndoStack {
public:
    explicit UndoStack(std::size_t max_depth = 200);

    base::Result<void> push_and_execute(std::unique_ptr<ICommand> command);
    base::Result<void> undo();
    base::Result<void> redo();

    bool can_undo() const noexcept { return cursor_ > 0; }
    bool can_redo() const noexcept { return cursor_ < commands_.size(); }
    std::size_t undo_count() const noexcept { return cursor_; }
    std::size_t redo_count() const noexcept { return commands_.size() - cursor_; }
    void clear() noexcept { commands_.clear(); cursor_ = 0; }

private:
    std::vector<std::unique_ptr<ICommand>> commands_;
    std::size_t cursor_{0};
    std::size_t max_depth_;
};

} // namespace aster::edit
