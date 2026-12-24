#pragma once

#include <aster/base/export.hpp>

#include <cstdint>
#include <string>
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

/// 跨平台统一字体栈接口
///
/// 重要：绝不使用 DirectWrite / CoreText 作为排版后端，否则同一文档在
/// Windows 与 macOS 上会出现不同页数，破坏「离线文档」的确定性。
class IFontStack {
public:
    virtual ~IFontStack() = default;
    virtual ResolvedFont resolve(const FontRequest& request) const noexcept = 0;
    virtual std::vector<std::string> available_families() const = 0;
};

class ASTER_API StubFontStack final : public IFontStack {
public:
    ResolvedFont resolve(const FontRequest& request) const noexcept override;
    std::vector<std::string> available_families() const override;
};

} // namespace aster::font
