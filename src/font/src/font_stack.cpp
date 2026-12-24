#include <aster/font/font_stack.hpp>

namespace aster::font {

ResolvedFont StubFontStack::resolve(const FontRequest& request) const noexcept {
    // M0 地基阶段：仅返回确定性占位结果；M2 接入 FreeType + fontconfig + HarfBuzz + ICU
    ResolvedFont result;
    result.postscript_name = request.family + (request.bold ? "-Bold" : "-Regular");
    result.size_pt = request.size_pt;
    result.glyph_id = 0;
    return result;
}

std::vector<std::string> StubFontStack::available_families() const {
    return {"sans-serif", "serif", "monospace"};
}

} // namespace aster::font
