#pragma once

#include <aster/base/export.hpp>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace aster::font {

/// 字体请求：跨平台统一字体栈的输入
struct FontRequest {
    std::string family{"sans-serif"};
    double size_pt{10.5};
    bool bold{false};
    bool italic{false};
    std::string script{"Latn"};
};

/// 解析后的字体运行：HarfBuzz 整形 + ICU 断行 + FreeType 轮廓的共同输入
struct ResolvedFont {
    std::string postscript_name;
    std::string file_path;
    double size_pt{10.5};
    std::uint32_t glyph_id{0};
};

/// 单个整形字形（坐标单位：pt，与平台 DPI 无关）
struct ShapedGlyph {
    std::uint32_t glyph_id{0};
    double x_advance{0.0};
    double y_advance{0.0};
    double x_offset{0.0};
    double y_offset{0.0};
    std::size_t cluster{0};  ///< 输入 UTF-8 字节偏移
};

/// HarfBuzz 整形结果：屏幕、打印、PDF 共享同一几何
struct ShapedRun {
    std::string font_file;
    std::string postscript_name;
    double size_pt{10.5};
    double ascent_pt{0.0};
    double descent_pt{0.0};
    double line_height_pt{0.0};
    double width_pt{0.0};
    std::vector<ShapedGlyph> glyphs;
};

/// 跨平台统一字体栈接口
///
/// 重要：绝不使用 DirectWrite / CoreText 作为排版后端，否则同一文档在
/// Windows 与 macOS 上会出现不同页数，破坏「离线文档」的确定性。
class IFontStack {
public:
    virtual ~IFontStack() = default;
    virtual ResolvedFont resolve(const FontRequest& request) const noexcept = 0;
    virtual std::vector<std::string> available_families() const = 0;

    /// 用 FreeType + HarfBuzz 整形一段 UTF-8 文本，返回精确字形推进与行高
    virtual ShapedRun shape(const FontRequest& request,
                            std::string_view utf8) const = 0;

    /// 用 ICU 计算合法断行机会（UTF-8 字节偏移，升序，含 0 与末尾）
    virtual std::vector<std::size_t> line_break_opportunities(
        std::string_view utf8) const = 0;

    virtual std::string backend_name() const noexcept = 0;
};

class ASTER_API StubFontStack final : public IFontStack {
public:
    ResolvedFont resolve(const FontRequest& request) const noexcept override;
    std::vector<std::string> available_families() const override;
    ShapedRun shape(const FontRequest& request, std::string_view utf8) const override;
    std::vector<std::size_t> line_break_opportunities(std::string_view utf8) const override;
    std::string backend_name() const noexcept override { return "stub"; }
};

class ASTER_API FreeTypeFontStack final : public IFontStack {
public:
    FreeTypeFontStack();
    ~FreeTypeFontStack() override;
    FreeTypeFontStack(const FreeTypeFontStack&) = delete;
    FreeTypeFontStack& operator=(const FreeTypeFontStack&) = delete;

    ResolvedFont resolve(const FontRequest& request) const noexcept override;
    std::vector<std::string> available_families() const override;
    ShapedRun shape(const FontRequest& request, std::string_view utf8) const override;
    std::vector<std::size_t> line_break_opportunities(std::string_view utf8) const override;
    std::string backend_name() const noexcept override { return "freetype-harfbuzz-icu"; }

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

/// 优先返回真实 FreeType/HarfBuzz/ICU 后端；无依赖时回退 StubFontStack
ASTER_API std::unique_ptr<IFontStack> make_font_stack();

} // namespace aster::font
