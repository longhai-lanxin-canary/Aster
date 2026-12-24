#pragma once

#include <aster/base/export.hpp>

#include <cstdint>

namespace aster::layout {

/// 布局单位：1/7200 英寸（Twip 的 1/2），足以无损表达 OOXML 的 twip 与 pt
using Unit = std::int64_t;
constexpr Unit kUnitsPerInch = 7200;
constexpr Unit kUnitsPerPoint = 100;

constexpr Unit from_points(double pt) noexcept {
    return static_cast<Unit>(pt * static_cast<double>(kUnitsPerPoint));
}

constexpr double to_points(Unit u) noexcept {
    return static_cast<double>(u) / static_cast<double>(kUnitsPerPoint);
}

struct Size {
    Unit width{0};
    Unit height{0};
};

struct Rect {
    Unit x{0};
    Unit y{0};
    Unit width{0};
    Unit height{0};
};

struct Constraints {
    Unit min_width{0};
    Unit max_width{0};
    Unit min_height{0};
    Unit max_height{0};
};

/// L0–L4 五级缓存层级
enum class CacheLevel : unsigned char {
    L0_GlyphRun,    ///< 字形运行与整形结果
    L1_LineBreak,   ///< 断行结果
    L2_Paragraph,   ///< 段落度量
    L3_Page,        ///< 整页布局
    L4_Document,    ///< 完整分页结果
};

} // namespace aster::layout
