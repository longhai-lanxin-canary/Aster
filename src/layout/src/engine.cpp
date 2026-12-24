#include <aster/layout/engine.hpp>

#include <algorithm>

namespace aster::layout {

base::Result<std::vector<LineBox>> measure_and_break(
    std::string_view text, const Constraints& constraints) {
    if (constraints.max_width <= 0) {
        return base::Error::make(base::ErrorCode::InvalidArgument, "max_width must be positive");
    }
    // M0 地基阶段：按最大宽度的字符容量做确定性切分；
    // M2 替换为 HarfBuzz 整形 + ICU 断行 + Knuth-Plass 全局最优断行。
    constexpr Unit kApproxCharWidth = from_points(5.0);
    const std::size_t chars_per_line =
        std::max<std::size_t>(1, static_cast<std::size_t>(constraints.max_width / kApproxCharWidth));

    std::vector<LineBox> lines;
    std::size_t offset = 0;
    while (offset < text.size()) {
        const std::size_t count = std::min(chars_per_line, text.size() - offset);
        LineBox line;
        line.first_char = offset;
        line.char_count = count;
        line.bounds = Rect{0, static_cast<Unit>(lines.size()) * from_points(14.0),
                           static_cast<Unit>(count) * kApproxCharWidth, from_points(14.0)};
        lines.push_back(line);
        offset += count;
    }
    return lines;
}

base::Result<LayoutResult> StubLayoutEngine::paginate(
    const model::Document& doc, const Constraints& page_constraints) const {
    LayoutResult result;
    result.cache_level = CacheLevel::L0_GlyphRun;

    PageBox page;
    page.index = 0;
    page.content_area = Rect{0, 0, page_constraints.max_width,
                             page_constraints.max_height > 0 ? page_constraints.max_height : 1};
    const auto counts = doc.state_counts();
    // 每个已建模节点生成一行占位，验证接口链路；非真实分页实现
    for (std::size_t i = 0; i < counts.modelled; ++i) {
        LineBox line;
        line.first_char = 0;
        line.char_count = 0;
        line.bounds = Rect{0, static_cast<Unit>(i) * from_points(14.0), 0, from_points(14.0)};
        page.lines.push_back(line);
    }
    result.pages.push_back(page);
    return result;
}

} // namespace aster::layout
