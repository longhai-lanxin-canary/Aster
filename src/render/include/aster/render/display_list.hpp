#pragma once

#include <aster/base/export.hpp>
#include <aster/layout/metrics.hpp>
#include <aster/layout/writer_layout.hpp>

#include <cstdint>
#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace aster::render {

/// 绘制指令：屏幕、打印、PDF 导出共享同一条指令流，确保三处像素一致
struct DrawText {
    layout::Rect bounds;
    std::uint32_t font_id{0};
    std::string text;
};

struct DrawRect {
    layout::Rect bounds;
    std::uint32_t color_argb{0};
    bool filled{false};
};

struct DrawLine {
    layout::Unit x1{0};
    layout::Unit y1{0};
    layout::Unit x2{0};
    layout::Unit y2{0};
    layout::Unit thickness{0};
};

using DrawCommand = std::variant<DrawText, DrawRect, DrawLine>;

class ASTER_API DisplayList {
public:
    void append(DrawCommand command);
    std::size_t size() const noexcept { return commands_.size(); }
    const std::vector<DrawCommand>& commands() const noexcept { return commands_; }
    void clear() noexcept { commands_.clear(); }

private:
    std::vector<DrawCommand> commands_;
};

/// 由统一排版结果生成屏幕 / 打印 / PDF 共享的绘制指令流
ASTER_API DisplayList build_display_list(const layout::WriterLayoutResult& layout);

} // namespace aster::render
