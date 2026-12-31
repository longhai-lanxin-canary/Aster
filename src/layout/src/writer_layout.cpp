#include <aster/layout/writer_layout.hpp>

#include <algorithm>
#include <cmath>

namespace aster::layout {
namespace {

std::size_t next_utf8_boundary(std::string_view text, std::size_t pos) noexcept {
    if (pos >= text.size()) return text.size();
    const auto b0 = static_cast<unsigned char>(text[pos]);
    std::size_t len = 1;
    if ((b0 & 0xE0u) == 0xC0u) len = 2;
    else if ((b0 & 0xF0u) == 0xE0u) len = 3;
    else if ((b0 & 0xF8u) == 0xF0u) len = 4;
    return std::min(text.size(), pos + len);
}

RenderedPage make_page(std::uint32_t index, const PageSetup& setup) {
    RenderedPage page;
    page.index = index;
    page.bounds = Rect{0, 0, setup.page_width, setup.page_height};
    page.content_area = Rect{setup.margin_left, setup.margin_top,
                             setup.page_width - setup.margin_left - setup.margin_right,
                             setup.page_height - setup.margin_top - setup.margin_bottom};
    return page;
}

} // namespace

WriterLayoutResult layout_paragraphs(
    const std::vector<FormattedParagraph>& paragraphs,
    const PageSetup& setup,
    const font::IFontStack& fonts) {
    WriterLayoutResult result;
    const double max_width_pt = to_points(setup.page_width - setup.margin_left - setup.margin_right);
    const double margin_top_pt = to_points(setup.margin_top);
    const double bottom_pt = to_points(setup.page_height - setup.margin_bottom);
    const double x_pt = to_points(setup.margin_left);
    if (max_width_pt <= 0.0 || bottom_pt <= margin_top_pt) return result;

    result.pages.push_back(make_page(0, setup));
    double y_pt = margin_top_pt;
    auto new_page = [&]() {
        result.pages.push_back(make_page(static_cast<std::uint32_t>(result.pages.size()), setup));
        y_pt = margin_top_pt;
    };

    for (std::size_t pi = 0; pi < paragraphs.size(); ++pi) {
        const auto& para = paragraphs[pi];
        y_pt += to_points(para.space_before);
        const std::string_view text{para.text};
        const auto breaks = fonts.line_break_opportunities(text);
        std::size_t line_start = 0;
        do {
            std::size_t chosen = line_start;
            for (const std::size_t brk : breaks) {
                if (brk <= line_start || brk > text.size()) continue;
                const auto width = fonts.shape(
                    para.font, text.substr(line_start, brk - line_start)).width_pt;
                if (width <= max_width_pt + 1e-6) {
                    chosen = brk;
                } else {
                    break;
                }
            }
            if (chosen == line_start) chosen = next_utf8_boundary(text, line_start);
            if (chosen == line_start) chosen = text.size();

            const auto run = fonts.shape(para.font, text.substr(line_start, chosen - line_start));
            const double line_height = std::max(
                run.line_height_pt * para.line_spacing,
                para.font.size_pt * para.line_spacing);
            if (y_pt + line_height > bottom_pt && !result.pages.back().lines.empty()) {
                new_page();
            }
            RenderedLine line;
            line.paragraph_index = pi;
            line.char_begin = line_start;
            line.char_count = chosen - line_start;
            line.x_pt = x_pt;
            line.y_pt = y_pt;
            line.width_pt = run.width_pt;
            line.ascent_pt = run.ascent_pt;
            line.descent_pt = run.descent_pt;
            line.line_height_pt = line_height;
            line.text = std::string{text.substr(line_start, chosen - line_start)};
            result.pages.back().lines.push_back(std::move(line));
            ++result.total_lines;
            y_pt += line_height;
            line_start = chosen;
        } while (line_start < text.size());
        y_pt += to_points(para.space_after);
    }
    return result;
}

WriterLayoutResult layout_paragraphs(
    const std::vector<FormattedParagraph>& paragraphs,
    const PageSetup& setup) {
    const auto fonts = font::make_font_stack();
    return layout_paragraphs(paragraphs, setup, *fonts);
}

} // namespace aster::layout
