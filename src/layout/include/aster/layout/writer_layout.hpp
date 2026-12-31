#pragma once

#include <aster/base/export.hpp>
#include <aster/font/font_stack.hpp>
#include <aster/layout/metrics.hpp>

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace aster::layout {

/// A4 页面 + 1 英寸边距（与 OOXML 默认一致），单位 1/7200 英寸
struct PageSetup {
    Unit page_width{from_points(595.28)};
    Unit page_height{from_points(841.89)};
    Unit margin_left{from_points(72.0)};
    Unit margin_right{from_points(72.0)};
    Unit margin_top{from_points(72.0)};
    Unit margin_bottom{from_points(72.0)};
};

struct FormattedParagraph {
    std::string text;
    font::FontRequest font;
    Unit space_before{0};
    Unit space_after{0};
    double line_spacing{1.2};
};

/// 一行已排定的文本：字符范围为段落 UTF-8 字节偏移，供光标与选区映射
struct RenderedLine {
    std::size_t paragraph_index{0};
    std::size_t char_begin{0};
    std::size_t char_count{0};
    double x_pt{0.0};
    double y_pt{0.0};
    double width_pt{0.0};
    double ascent_pt{0.0};
    double descent_pt{0.0};
    double line_height_pt{0.0};
    std::string text;
};

struct RenderedPage {
    std::uint32_t index{0};
    Rect bounds;
    Rect content_area;
    std::vector<RenderedLine> lines;
};

struct WriterLayoutResult {
    std::vector<RenderedPage> pages;
    std::size_t total_lines{0};
};

/// 真实排版流水线：ICU 断行机会 → HarfBuzz/FreeType 精确测宽 → 分页。
/// 不依赖 Qt / DirectWrite / CoreText，三平台给定同一字体栈输出完全一致。
ASTER_API WriterLayoutResult layout_paragraphs(
    const std::vector<FormattedParagraph>& paragraphs,
    const PageSetup& setup,
    const font::IFontStack& fonts);

/// 使用默认统一字体栈的便捷入口
ASTER_API WriterLayoutResult layout_paragraphs(
    const std::vector<FormattedParagraph>& paragraphs,
    const PageSetup& setup = {});

} // namespace aster::layout
