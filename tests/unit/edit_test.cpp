#include "test_framework.hpp"

#include <aster/edit/command.hpp>

namespace {

class CounterCommand final : public aster::edit::ICommand {
public:
    CounterCommand(int& value, int delta) : value_(value), delta_(delta) {}
    std::string_view label() const noexcept override { return "counter"; }
    aster::base::Result<void> execute() override { value_ += delta_; return {}; }
    aster::base::Result<void> undo() override { value_ -= delta_; return {}; }

private:
    int& value_;
    int delta_;
};

} // namespace

void test_edit() {
    using namespace aster::edit;

    int value = 0;
    UndoStack stack{3};
    ASTER_CHECK(!stack.can_undo());
    ASTER_CHECK(stack.push_and_execute(std::make_unique<CounterCommand>(value, 5)).has_value());
    ASTER_CHECK(stack.push_and_execute(std::make_unique<CounterCommand>(value, 7)).has_value());
    ASTER_CHECK(value == 12);

    ASTER_CHECK(stack.undo().has_value());
    ASTER_CHECK(value == 5);
    ASTER_CHECK(stack.can_redo());
    ASTER_CHECK(stack.redo().has_value());
    ASTER_CHECK(value == 12);

    // 撤销后执行新命令应截断 redo 分支
    ASTER_CHECK(stack.undo().has_value());
    ASTER_CHECK(stack.push_and_execute(std::make_unique<CounterCommand>(value, 100)).has_value());
    ASTER_CHECK(value == 105);
    ASTER_CHECK(!stack.can_redo());

    // 栈深度上限
    ASTER_CHECK(stack.push_and_execute(std::make_unique<CounterCommand>(value, 1)).has_value());
    ASTER_CHECK(stack.push_and_execute(std::make_unique<CounterCommand>(value, 1)).has_value());
    ASTER_CHECK(stack.undo_count() == 3);
    stack.clear();
    ASTER_CHECK(!stack.can_undo());
}
