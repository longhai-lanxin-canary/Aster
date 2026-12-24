#pragma once

#include <aster/base/export.hpp>
#include <aster/base/result.hpp>
#include <aster/layout/metrics.hpp>
#include <aster/model/document.hpp>

#include <string>
#include <vector>

namespace aster::layout {

struct LineBox {
    Rect bounds;
    std::size_t first_char{0};
    std::size_t char_count{0};
    double penalty{0.0};   ///< Knuth-Plass 断行代价
};

struct PageBox {
    std::uint32_t index{0};
    Rect content_area;
    std::vector<LineBox> lines;
};

struct LayoutResult {
    std::vector<PageBox> pages;
    CacheLevel cache_level{CacheLevel::L0_GlyphRun};
};

/// 排版引擎三段式流水线：Measure → Break → Paginate
class ILayoutEngine {
public:
    virtual ~ILayoutEngine() = default;
    virtual base::Result<LayoutResult> paginate(const model::Document& doc,
                                                const Constraints& page_constraints) const = 0;
};

class ASTER_API StubLayoutEngine final : public ILayoutEngine {
public:
    base::Result<LayoutResult> paginate(const model::Document& doc,
                                        const Constraints& page_constraints) const override;
};

/// 显示列表生成前的纯几何计算，供单元测试与兼容性差分使用
ASTER_API base::Result<std::vector<LineBox>> measure_and_break(
    std::string_view text, const Constraints& constraints);

} // namespace aster::layout
