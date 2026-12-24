#include <aster/render/display_list.hpp>

namespace aster::render {

void DisplayList::append(DrawCommand command) {
    commands_.push_back(std::move(command));
}

} // namespace aster::render
