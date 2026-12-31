#include <aster/font/font_stack.hpp>

namespace aster::font {
namespace {

std::size_t utf8_codepoint_length(unsigned char lead) noexcept {
    if (lead < 0x80u) return 1;
    if ((lead & 0xE0u) == 0xC0u) return 2;
    if ((lead & 0xF0u) == 0xE0u) return 3;
    if ((lead & 0xF8u) == 0xF0u) return 4;
    return 1;
}

} // namespace

ResolvedFont StubFontStack::resolve(const FontRequest& request) const noexcept {
    ResolvedFont result;
    result.postscript_name = request.family + (request.bold ? "-Bold" : "-Regular");
    result.size_pt = request.size_pt;
    result.glyph_id = 0;
    return result;
}

std::vector<std::string> StubFontStack::available_families() const {
    return {"sans-serif", "serif", "monospace"};
}

ShapedRun StubFontStack::shape(const FontRequest& request, std::string_view utf8) const {
    ShapedRun run;
    run.font_file = request.family;
    run.postscript_name = resolve(request).postscript_name;
    run.size_pt = request.size_pt;
    run.ascent_pt = request.size_pt * 0.8;
    run.descent_pt = request.size_pt * 0.2;
    run.line_height_pt = request.size_pt * 1.2;
    std::size_t i = 0;
    while (i < utf8.size()) {
        const std::size_t len = utf8_codepoint_length(static_cast<unsigned char>(utf8[i]));
        const bool wide = len >= 3;
        ShapedGlyph glyph;
        glyph.glyph_id = static_cast<std::uint32_t>(i + 1);
        glyph.x_advance = request.size_pt * (wide ? 1.0 : 0.5);
        glyph.cluster = i;
        run.glyphs.push_back(glyph);
        run.width_pt += glyph.x_advance;
        i += len;
    }
    return run;
}

std::vector<std::size_t> StubFontStack::line_break_opportunities(std::string_view utf8) const {
    std::vector<std::size_t> breaks{0};
    for (std::size_t i = 0; i < utf8.size();) {
        const std::size_t len = utf8_codepoint_length(static_cast<unsigned char>(utf8[i]));
        const std::size_t next = i + len;
        if (utf8[i] == ' ' || len >= 3) breaks.push_back(next);
        i = next;
    }
    if (breaks.back() != utf8.size()) breaks.push_back(utf8.size());
    return breaks;
}

std::unique_ptr<IFontStack> make_font_stack() {
#if defined(ASTER_HAS_FREETYPE)
    return std::make_unique<FreeTypeFontStack>();
#else
    return std::make_unique<StubFontStack>();
#endif
}

} // namespace aster::font
