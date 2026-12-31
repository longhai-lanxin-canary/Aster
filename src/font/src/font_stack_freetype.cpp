#include <aster/font/font_stack.hpp>

#include <ft2build.h>
#include FT_FREETYPE_H

#include <hb-ft.h>
#include <hb.h>
#include <unicode/ubrk.h>

#include <algorithm>
#include <filesystem>
#include <string>
#include <vector>

namespace aster::font {
namespace {

namespace fs = std::filesystem;

bool is_cjk_request(const FontRequest& r) noexcept {
    if (r.script == "Hans" || r.script == "Hant" || r.script == "Jpan" || r.script == "Kore") {
        return true;
    }
    return r.family.find("CJK") != std::string::npos ||
           r.family.find("宋") != std::string::npos ||
           r.family.find("黑") != std::string::npos;
}

std::vector<std::string> candidate_files(const FontRequest& r) {
    std::vector<std::string> out;
    const bool bold = r.bold;
    auto add = [&](const char* path) { out.emplace_back(path); };

    if (is_cjk_request(r)) {
        add(bold ? "/usr/share/fonts/opentype/noto/NotoSansCJK-Bold.ttc"
                 : "/usr/share/fonts/opentype/noto/NotoSansCJK-Regular.ttc");
        add(bold ? "/usr/share/fonts/opentype/noto/NotoSerifCJK-Bold.ttc"
                 : "/usr/share/fonts/opentype/noto/NotoSerifCJK-Regular.ttc");
    }
    if (r.family.find("mono") != std::string::npos) {
        add(bold ? "/usr/share/fonts/truetype/dejavu/DejaVuSansMono-Bold.ttf"
                 : "/usr/share/fonts/truetype/dejavu/DejaVuSansMono.ttf");
        add(bold ? "/usr/share/fonts/truetype/liberation/LiberationMono-Bold.ttf"
                 : "/usr/share/fonts/truetype/liberation/LiberationMono-Regular.ttf");
    } else if (r.family.find("serif") != std::string::npos) {
        add(bold ? "/usr/share/fonts/truetype/dejavu/DejaVuSerif-Bold.ttf"
                 : "/usr/share/fonts/truetype/dejavu/DejaVuSerif.ttf");
        add(bold ? "/usr/share/fonts/truetype/liberation/LiberationSerif-Bold.ttf"
                 : "/usr/share/fonts/truetype/liberation/LiberationSerif-Regular.ttf");
    }
    add(bold ? "/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf"
             : "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf");
    add(bold ? "/usr/share/fonts/truetype/liberation/LiberationSans-Bold.ttf"
             : "/usr/share/fonts/truetype/liberation/LiberationSans-Regular.ttf");
    if (is_cjk_request(r)) {
        add(bold ? "/usr/share/fonts/opentype/noto/NotoSansCJK-Bold.ttc"
                 : "/usr/share/fonts/opentype/noto/NotoSansCJK-Regular.ttc");
    }
    return out;
}

std::string first_existing(const FontRequest& r) {
    for (const auto& path : candidate_files(r)) {
        std::error_code ec;
        if (fs::is_regular_file(path, ec)) return path;
    }
    return {};
}

} // namespace

struct FreeTypeFontStack::Impl {
    FT_Library library{nullptr};

    Impl() {
        if (FT_Init_FreeType(&library) != 0) library = nullptr;
    }
    ~Impl() {
        if (library != nullptr) FT_Done_FreeType(library);
    }
};

FreeTypeFontStack::FreeTypeFontStack() : impl_(std::make_unique<Impl>()) {}
FreeTypeFontStack::~FreeTypeFontStack() = default;

ResolvedFont FreeTypeFontStack::resolve(const FontRequest& request) const noexcept {
    ResolvedFont out;
    out.size_pt = request.size_pt;
    out.postscript_name = StubFontStack{}.resolve(request).postscript_name;
    if (impl_ == nullptr || impl_->library == nullptr) return out;

    const std::string path = first_existing(request);
    if (path.empty()) return out;
    FT_Face face = nullptr;
    if (FT_New_Face(impl_->library, path.c_str(), 0, &face) != 0) return out;
    if (const char* ps = FT_Get_Postscript_Name(face); ps != nullptr) {
        out.postscript_name = ps;
    }
    out.file_path = path;
    if (FT_Set_Char_Size(face, 0, static_cast<FT_UInt>(request.size_pt * 64.0 + 0.5),
                         72, 72) == 0) {
        out.glyph_id = FT_Get_Char_Index(face, 'A');
    }
    FT_Done_Face(face);
    return out;
}

std::vector<std::string> FreeTypeFontStack::available_families() const {
    std::vector<std::string> families{"sans-serif", "serif", "monospace", "CJK"};
    families.erase(std::remove_if(families.begin(), families.end(), [&](const std::string& f) {
        FontRequest req;
        req.family = f;
        return first_existing(req).empty();
    }), families.end());
    return families;
}

ShapedRun FreeTypeFontStack::shape(const FontRequest& request, std::string_view utf8) const {
    ShapedRun run;
    run.size_pt = request.size_pt;
    const StubFontStack fallback;
    if (impl_ == nullptr || impl_->library == nullptr) {
        return fallback.shape(request, utf8);
    }
    const std::string path = first_existing(request);
    if (path.empty()) return fallback.shape(request, utf8);

    FT_Face face = nullptr;
    if (FT_New_Face(impl_->library, path.c_str(), 0, &face) != 0) {
        return fallback.shape(request, utf8);
    }
    if (FT_Set_Char_Size(face, 0, static_cast<FT_UInt>(request.size_pt * 64.0 + 0.5),
                         72, 72) != 0) {
        FT_Done_Face(face);
        return fallback.shape(request, utf8);
    }
    run.font_file = path;
    if (const char* ps = FT_Get_Postscript_Name(face); ps != nullptr) {
        run.postscript_name = ps;
    }
    run.ascent_pt = static_cast<double>(face->size->metrics.ascender) / 64.0;
    run.descent_pt = static_cast<double>(face->size->metrics.descender) / 64.0;
    run.line_height_pt = static_cast<double>(face->size->metrics.height) / 64.0;
    if (run.line_height_pt <= 0.0) run.line_height_pt = request.size_pt * 1.2;

    hb_face_t* hb_face = hb_ft_face_create_cached(face);
    hb_font_t* hb_font = hb_font_create(hb_face);
    const unsigned upem = hb_face_get_upem(hb_face);
    hb_font_set_scale(hb_font, static_cast<int>(upem), static_cast<int>(upem));

    hb_buffer_t* buf = hb_buffer_create();
    hb_buffer_add_utf8(buf, utf8.data(), static_cast<int>(utf8.size()), 0,
                       static_cast<int>(utf8.size()));
    hb_buffer_guess_segment_properties(buf);
    hb_shape(hb_font, buf, nullptr, 0);

    unsigned glyph_count = 0;
    const hb_glyph_info_t* infos = hb_buffer_get_glyph_infos(buf, &glyph_count);
    const hb_glyph_position_t* positions = hb_buffer_get_glyph_positions(buf, &glyph_count);
    const double scale = request.size_pt / static_cast<double>(upem > 0 ? upem : 1u);
    run.glyphs.reserve(glyph_count);
    for (unsigned i = 0; i < glyph_count; ++i) {
        ShapedGlyph g;
        g.glyph_id = infos[i].codepoint;
        g.cluster = static_cast<std::size_t>(infos[i].cluster);
        g.x_advance = static_cast<double>(positions[i].x_advance) * scale;
        g.y_advance = static_cast<double>(positions[i].y_advance) * scale;
        g.x_offset = static_cast<double>(positions[i].x_offset) * scale;
        g.y_offset = static_cast<double>(positions[i].y_offset) * scale;
        run.width_pt += g.x_advance;
        run.glyphs.push_back(g);
    }

    hb_buffer_destroy(buf);
    hb_font_destroy(hb_font);
    hb_face_destroy(hb_face);
    FT_Done_Face(face);
    return run;
}

std::vector<std::size_t> FreeTypeFontStack::line_break_opportunities(
    std::string_view utf8) const {
    std::u16string u16;
    std::vector<std::size_t> utf8_offsets;
    u16.reserve(utf8.size());
    utf8_offsets.reserve(utf8.size() + 1);
    for (std::size_t i = 0; i < utf8.size();) {
        const auto b0 = static_cast<unsigned char>(utf8[i]);
        std::uint32_t cp = 0;
        std::size_t len = 1;
        if (b0 < 0x80u) {
            cp = b0;
        } else if ((b0 & 0xE0u) == 0xC0u && i + 1 < utf8.size()) {
            cp = ((b0 & 0x1Fu) << 6) |
                 (static_cast<unsigned char>(utf8[i + 1]) & 0x3Fu);
            len = 2;
        } else if ((b0 & 0xF0u) == 0xE0u && i + 2 < utf8.size()) {
            cp = ((b0 & 0x0Fu) << 12) |
                 ((static_cast<unsigned char>(utf8[i + 1]) & 0x3Fu) << 6) |
                 (static_cast<unsigned char>(utf8[i + 2]) & 0x3Fu);
            len = 3;
        } else if ((b0 & 0xF8u) == 0xF0u && i + 3 < utf8.size()) {
            cp = ((b0 & 0x07u) << 18) |
                 ((static_cast<unsigned char>(utf8[i + 1]) & 0x3Fu) << 12) |
                 ((static_cast<unsigned char>(utf8[i + 2]) & 0x3Fu) << 6) |
                 (static_cast<unsigned char>(utf8[i + 3]) & 0x3Fu);
            len = 4;
        }
        utf8_offsets.push_back(i);
        if (cp <= 0xFFFFu) {
            u16.push_back(static_cast<char16_t>(cp));
        } else {
            cp -= 0x10000u;
            u16.push_back(static_cast<char16_t>(0xD800u + (cp >> 10)));
            utf8_offsets.push_back(i);
            u16.push_back(static_cast<char16_t>(0xDC00u + (cp & 0x3FFu)));
        }
        i += len;
    }
    utf8_offsets.push_back(utf8.size());

    std::vector<std::size_t> breaks{0};
    UErrorCode status = U_ZERO_ERROR;
    UBreakIterator* it = ubrk_open(UBRK_LINE, "",
                                   reinterpret_cast<const UChar*>(u16.data()),
                                   static_cast<int32_t>(u16.size()), &status);
    if (U_FAILURE(status) || it == nullptr) {
        if (it != nullptr) ubrk_close(it);
        return StubFontStack{}.line_break_opportunities(utf8);
    }
    for (int32_t pos = ubrk_first(it); pos != UBRK_DONE; pos = ubrk_next(it)) {
        const auto idx = static_cast<std::size_t>(pos);
        if (idx < utf8_offsets.size()) {
            const auto offset = utf8_offsets[idx];
            if (breaks.back() != offset) breaks.push_back(offset);
        }
    }
    ubrk_close(it);
    if (breaks.back() != utf8.size()) breaks.push_back(utf8.size());
    return breaks;
}

} // namespace aster::font
