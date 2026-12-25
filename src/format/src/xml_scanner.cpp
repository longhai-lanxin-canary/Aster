#include <aster/format/xml_scanner.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>

namespace aster::format {
namespace {

using base::Byte;
using base::ByteView;
using base::Error;
using base::ErrorCode;

constexpr bool is_name_char(char c) noexcept {
    const auto u = static_cast<unsigned char>(c);
    return (u >= 'a' && u <= 'z') || (u >= 'A' && u <= 'Z') ||
           (u >= '0' && u <= '9') || c == ':' || c == '_' || c == '-' ||
           c == '.' || u >= 0x80;
}

constexpr bool is_space(char c) noexcept {
    return c == ' ' || c == '\t' || c == '\r' || c == '\n';
}

std::string_view name_at(std::string_view sv, std::size_t pos) {
    std::size_t end = pos;
    while (end < sv.size() && is_name_char(sv[end])) {
        ++end;
    }
    return sv.substr(pos, end - pos);
}

/// 扫描开始标签的属性区，返回 '>' 的位置与是否自闭合；跳过引号内的 '>'
bool scan_tag_tail(std::string_view sv, std::size_t pos,
                   std::size_t& tag_end, bool& self_closing) {
    char quote = '\0';
    bool last_non_space_slash = false;
    for (std::size_t i = pos; i < sv.size(); ++i) {
        const char c = sv[i];
        if (quote != '\0') {
            if (c == quote) {
                quote = '\0';
            }
            continue;
        }
        if (c == '"' || c == '\'') {
            quote = c;
            last_non_space_slash = false;
            continue;
        }
        if (c == '>') {
            tag_end = i + 1;
            self_closing = last_non_space_slash;
            return true;
        }
        if (!is_space(c)) {
            last_non_space_slash = (c == '/');
        }
    }
    return false;
}

struct OpenElement {
    std::string_view name;
    std::size_t begin{0};
    std::size_t open_tag_end{0};
    std::size_t depth{0};
};

} // namespace

base::Result<XmlScanResult> scan_xml_elements(ByteView bytes) {
    if (bytes.data == nullptr && bytes.size != 0) {
        return Error::make(ErrorCode::InvalidArgument, "null xml buffer");
    }
    const std::string_view sv{reinterpret_cast<const char*>(bytes.data), bytes.size};
    XmlScanResult result;
    std::vector<OpenElement> stack;

    std::size_t i = 0;
    while (i < sv.size()) {
        const std::size_t lt = sv.find('<', i);
        if (lt == std::string_view::npos) {
            break;
        }
        if (lt + 1 >= sv.size()) {
            return Error::make(ErrorCode::CorruptData, "truncated '<' at eof");
        }
        const char next = sv[lt + 1];

        // 处理指令（含 XML 声明）、注释、CDATA、DOCTYPE
        if (next == '?') {
            const std::size_t close = sv.find("?>", lt + 2);
            if (close == std::string_view::npos) {
                return Error::make(ErrorCode::CorruptData, "unterminated processing instruction");
            }
            i = close + 2;
            continue;
        }
        if (next == '!') {
            if (sv.substr(lt).starts_with("<!--")) {
                const std::size_t close = sv.find("-->", lt + 4);
                if (close == std::string_view::npos) {
                    return Error::make(ErrorCode::CorruptData, "unterminated comment");
                }
                i = close + 3;
                continue;
            }
            if (sv.substr(lt).starts_with("<![CDATA[")) {
                const std::size_t close = sv.find("]]>", lt + 9);
                if (close == std::string_view::npos) {
                    return Error::make(ErrorCode::CorruptData, "unterminated cdata");
                }
                i = close + 3;
                continue;
            }
            // DTD / 条件段：跳过引号与内部 [...] 集合，直到 '>'
            std::size_t j = lt + 2;
            int bracket_depth = 0;
            char quote = '\0';
            bool found = false;
            for (; j < sv.size(); ++j) {
                const char c = sv[j];
                if (quote != '\0') {
                    if (c == quote) quote = '\0';
                    continue;
                }
                if (c == '"' || c == '\'') { quote = c; continue; }
                if (c == '[') { ++bracket_depth; continue; }
                if (c == ']') { bracket_depth = std::max(0, bracket_depth - 1); continue; }
                if (c == '>' && bracket_depth == 0) { found = true; break; }
            }
            if (!found) {
                return Error::make(ErrorCode::CorruptData, "unterminated declaration");
            }
            i = j + 1;
            continue;
        }
        if (next == '/') {
            const std::size_t name_pos = lt + 2;
            const auto name = name_at(sv, name_pos);
            if (name.empty()) {
                return Error::make(ErrorCode::CorruptData, "empty end tag name");
            }
            std::size_t gt = name_pos + name.size();
            while (gt < sv.size() && is_space(sv[gt])) { ++gt; }
            if (gt >= sv.size() || sv[gt] != '>') {
                return Error::make(ErrorCode::CorruptData, "malformed end tag");
            }
            if (stack.empty()) {
                return Error::make(ErrorCode::CorruptData,
                                   "unexpected end tag </" + std::string(name) + ">");
            }
            const auto open = stack.back();
            if (open.name != name) {
                return Error::make(ErrorCode::CorruptData,
                                   "mismatched end tag </" + std::string(name) +
                                       "> expected </" + std::string(open.name) + ">");
            }
            stack.pop_back();
            result.elements.push_back(XmlElementSpan{
                open.begin, gt + 1, open.open_tag_end, open.name, open.depth, false});
            i = gt + 1;
            continue;
        }

        // 普通开始标签
        const std::size_t name_pos = lt + 1;
        const auto name = name_at(sv, name_pos);
        if (name.empty()) {
            return Error::make(ErrorCode::CorruptData, "empty start tag name");
        }
        std::size_t tag_end = 0;
        bool self_closing = false;
        if (!scan_tag_tail(sv, name_pos + name.size(), tag_end, self_closing)) {
            return Error::make(ErrorCode::CorruptData,
                               "unterminated start tag <" + std::string(name) + ">");
        }
        const std::size_t depth = stack.size();
        if (self_closing) {
            result.elements.push_back(XmlElementSpan{
                lt, tag_end, tag_end, name, depth, true});
        } else {
            stack.push_back(OpenElement{name, lt, tag_end, depth});
        }
        i = tag_end;
    }

    if (!stack.empty()) {
        return Error::make(ErrorCode::CorruptData,
                           "unclosed element <" + std::string(stack.back().name) + ">");
    }
    std::sort(result.elements.begin(), result.elements.end(),
              [](const XmlElementSpan& a, const XmlElementSpan& b) {
                  return a.begin < b.begin;
              });
    return result;
}

std::optional<std::string> xml_attribute(std::string_view document,
                                         const XmlElementSpan& element,
                                         std::string_view attr_name) {
    const std::size_t begin = element.begin + 1 + element.name.size();
    const std::size_t end = element.open_tag_end;
    if (end <= begin || end > document.size()) {
        return std::nullopt;
    }
    const auto tag = document.substr(begin, end - begin);
    std::size_t i = 0;
    while (i < tag.size()) {
        while (i < tag.size() && is_space(tag[i])) { ++i; }
        if (i >= tag.size() || tag[i] == '/') { break; }
        const std::size_t name_begin = i;
        while (i < tag.size() && !is_space(tag[i]) && tag[i] != '=' && tag[i] != '/') { ++i; }
        const auto key = tag.substr(name_begin, i - name_begin);
        while (i < tag.size() && is_space(tag[i])) { ++i; }
        if (i >= tag.size() || tag[i] != '=') { continue; }
        ++i;
        while (i < tag.size() && is_space(tag[i])) { ++i; }
        if (i >= tag.size() || (tag[i] != '"' && tag[i] != '\'')) { continue; }
        const char quote = tag[i++];
        const std::size_t val_begin = i;
        while (i < tag.size() && tag[i] != quote) { ++i; }
        const auto value = tag.substr(val_begin, i - val_begin);
        if (i < tag.size()) { ++i; }
        if (key == attr_name) {
            return decode_xml_text(value);
        }
    }
    return std::nullopt;
}

std::string decode_xml_text(std::string_view raw) {
    std::string out;
    out.reserve(raw.size());
    for (std::size_t i = 0; i < raw.size(); ++i) {
        if (raw[i] != '&') {
            out.push_back(raw[i]);
            continue;
        }
        const std::size_t semi = raw.find(';', i + 1);
        if (semi == std::string_view::npos || semi - i > 12) {
            out.push_back(raw[i]);
            continue;
        }
        const auto entity = raw.substr(i + 1, semi - i - 1);
        if (entity == "amp") { out.push_back('&'); }
        else if (entity == "lt") { out.push_back('<'); }
        else if (entity == "gt") { out.push_back('>'); }
        else if (entity == "quot") { out.push_back('"'); }
        else if (entity == "apos") { out.push_back('\''); }
        else if (entity.size() >= 2 && entity[0] == '#') {
            const bool hex = entity[1] == 'x' || entity[1] == 'X';
            const auto digits = entity.substr(hex ? 2 : 1);
            std::uint32_t code = 0;
            bool valid = !digits.empty();
            for (char c : digits) {
                unsigned d = 0;
                if (c >= '0' && c <= '9') d = static_cast<unsigned>(c - '0');
                else if (hex && c >= 'a' && c <= 'f') d = static_cast<unsigned>(c - 'a' + 10);
                else if (hex && c >= 'A' && c <= 'F') d = static_cast<unsigned>(c - 'A' + 10);
                else { valid = false; break; }
                code = code * (hex ? 16U : 10U) + d;
            }
            if (valid && code <= 0x10FFFF) {
                if (code < 0x80) {
                    out.push_back(static_cast<char>(code));
                } else if (code < 0x800) {
                    out.push_back(static_cast<char>(0xC0 | (code >> 6)));
                    out.push_back(static_cast<char>(0x80 | (code & 0x3F)));
                } else if (code < 0x10000) {
                    out.push_back(static_cast<char>(0xE0 | (code >> 12)));
                    out.push_back(static_cast<char>(0x80 | ((code >> 6) & 0x3F)));
                    out.push_back(static_cast<char>(0x80 | (code & 0x3F)));
                } else {
                    out.push_back(static_cast<char>(0xF0 | (code >> 18)));
                    out.push_back(static_cast<char>(0x80 | ((code >> 12) & 0x3F)));
                    out.push_back(static_cast<char>(0x80 | ((code >> 6) & 0x3F)));
                    out.push_back(static_cast<char>(0x80 | (code & 0x3F)));
                }
            } else {
                out.append(raw.substr(i, semi - i + 1));
            }
        } else {
            // 未知实体：原样保留，禁止静默丢弃
            out.append(raw.substr(i, semi - i + 1));
        }
        i = semi;
    }
    return out;
}

std::string encode_xml_text(std::string_view raw) {
    std::string out;
    out.reserve(raw.size());
    for (char c : raw) {
        switch (c) {
            case '&': out.append("&amp;"); break;
            case '<': out.append("&lt;"); break;
            case '>': out.append("&gt;"); break;
            default: out.push_back(c); break;
        }
    }
    return out;
}

std::string encode_xml_attr(std::string_view raw) {
    std::string out;
    out.reserve(raw.size());
    for (char c : raw) {
        switch (c) {
            case '&': out.append("&amp;"); break;
            case '<': out.append("&lt;"); break;
            case '>': out.append("&gt;"); break;
            case '"': out.append("&quot;"); break;
            default: out.push_back(c); break;
        }
    }
    return out;
}

std::vector<XmlElementSpan> xml_direct_children(const XmlScanResult& scan,
                                                const XmlElementSpan& parent) {
    std::vector<XmlElementSpan> out;
    const auto it = std::lower_bound(
        scan.elements.begin(), scan.elements.end(), parent.open_tag_end,
        [](const XmlElementSpan& e, std::size_t pos) { return e.begin < pos; });
    for (auto i = it; i != scan.elements.end() && i->begin < parent.end; ++i) {
        if (i->depth == parent.depth + 1 && i->end <= parent.end) {
            out.push_back(*i);
        }
    }
    return out;
}

} // namespace aster::format
