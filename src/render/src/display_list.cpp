#include <aster/render/display_list.hpp>

#include <utility>

namespace aster::render {

void DisplayList::append(DrawCommand command) {
    commands_.push_back(std::move(command));
}

DisplayList build_display_list(const layout::WriterLayoutResult& layout) {
    DisplayList list;
    for (const auto& page : layout.pages) {
        // 页面白底 + 1px 细边框（颜色由视图主题决定）
        list.append(DrawRect{page.bounds, 0xFFFFFFFF, true});
        list.append(DrawRect{page.bounds, 0xFFC8CDD3, false});
        list.append(DrawRect{page.content_area, 0xFFDCE1E6, false});
        for (const auto& line : page.lines) {
            const auto box = layout::Rect{
                page.bounds.x + layout::from_points(line.x_pt),
                page.bounds.y + layout::from_points(line.y_pt),
                layout::from_points(line.width_pt),
                layout::from_points(line.line_height_pt),
            };
            list.append(DrawText{box, 0, line.text});
        }
    }
    return list;
}

} // namespace aster::render
