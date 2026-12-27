#include <aster/sync/json.hpp>

#include <cctype>
#include <utility>

namespace aster::sync {
namespace {

void append_quoted(std::string& out, std::string_view s) {
    out.push_back('"');
    for (const char ch : s) {
        const auto c = static_cast<unsigned char>(ch);
        switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\b': out += "\\b"; break;
            case '\f': out += "\\f"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (c < 0x20) {
                    static constexpr char kDigits[] = "0123456789abcdef";
                    out += "\\u00";
                    out.push_back(kDigits[(c >> 4u) & 0xfu]);
                    out.push_back(kDigits[c & 0xfu]);
                } else {
                    out.push_back(static_cast<char>(c));
                }
        }
    }
    out.push_back('"');
}

struct Parser {
    std::string_view text;
    std::size_t pos{0};

    void skip_space() {
        while (pos < text.size() && (text[pos] == ' ' || text[pos] == '\n' ||
                                     text[pos] == '\r' || text[pos] == '\t')) {
            ++pos;
        }
    }
    bool eat(char c) {
        skip_space();
        if (pos < text.size() && text[pos] == c) { ++pos; return true; }
        return false;
    }
    std::optional<std::string> parse_string() {
        skip_space();
        if (pos >= text.size() || text[pos] != '"') return std::nullopt;
        ++pos;
        std::string out;
        while (pos < text.size()) {
            const char c = text[pos++];
            if (c == '"') return out;
            if (c != '\\') { out.push_back(c); continue; }
            if (pos >= text.size()) return std::nullopt;
            const char e = text[pos++];
            switch (e) {
                case '"': out.push_back('"'); break;
                case '\\': out.push_back('\\'); break;
                case '/': out.push_back('/'); break;
                case 'b': out.push_back('\b'); break;
                case 'f': out.push_back('\f'); break;
                case 'n': out.push_back('\n'); break;
                case 'r': out.push_back('\r'); break;
                case 't': out.push_back('\t'); break;
                case 'u': {
                    if (pos + 4 > text.size()) return std::nullopt;
                    unsigned value = 0;
                    for (int i = 0; i < 4; ++i) {
                        const char d = text[pos++];
                        value <<= 4u;
                        if (d >= '0' && d <= '9') value += static_cast<unsigned>(d - '0');
                        else if (d >= 'a' && d <= 'f') value += static_cast<unsigned>(d - 'a' + 10);
                        else if (d >= 'A' && d <= 'F') value += static_cast<unsigned>(d - 'A' + 10);
                        else return std::nullopt;
                    }
                    if (value < 0x80u) {
                        out.push_back(static_cast<char>(value));
                    } else if (value < 0x800u) {
                        out.push_back(static_cast<char>(0xc0u | (value >> 6u)));
                        out.push_back(static_cast<char>(0x80u | (value & 0x3fu)));
                    } else {
                        out.push_back(static_cast<char>(0xe0u | (value >> 12u)));
                        out.push_back(static_cast<char>(0x80u | ((value >> 6u) & 0x3fu)));
                        out.push_back(static_cast<char>(0x80u | (value & 0x3fu)));
                    }
                    break;
                }
                default: return std::nullopt;
            }
        }
        return std::nullopt;
    }
    std::optional<Json> parse_value(int depth) {
        if (depth > 32) return std::nullopt;
        skip_space();
        if (pos >= text.size()) return std::nullopt;
        const char c = text[pos];
        if (c == '"') {
            auto s = parse_string();
            if (!s) return std::nullopt;
            return Json::string_value(std::move(*s));
        }
        if (c == '{') {
            ++pos;
            Json obj = Json::object_value();
            if (eat('}')) return obj;
            for (;;) {
                auto key = parse_string();
                if (!key || !eat(':')) return std::nullopt;
                auto value = parse_value(depth + 1);
                if (!value) return std::nullopt;
                obj.set(std::move(*key), std::move(*value));
                if (eat('}')) return obj;
                if (!eat(',')) return std::nullopt;
            }
        }
        if (c == '[') {
            ++pos;
            Json arr = Json::array_value();
            if (eat(']')) return arr;
            for (;;) {
                auto value = parse_value(depth + 1);
                if (!value) return std::nullopt;
                arr.push(std::move(*value));
                if (eat(']')) return arr;
                if (!eat(',')) return std::nullopt;
            }
        }
        if (text.compare(pos, 4, "true") == 0) { pos += 4; return Json::boolean_value(true); }
        if (text.compare(pos, 5, "false") == 0) { pos += 5; return Json::boolean_value(false); }
        if (text.compare(pos, 4, "null") == 0) { pos += 4; return Json::null_value(); }
        // 整数（含负号）
        std::size_t start = pos;
        if (text[pos] == '-') ++pos;
        const std::size_t digit_start = pos;
        while (pos < text.size() && std::isdigit(static_cast<unsigned char>(text[pos]))) ++pos;
        if (pos == digit_start || pos > text.size()) return std::nullopt;
        const std::string_view token = text.substr(start, pos - start);
        try {
            return Json::int_value(std::stoll(std::string{token}));
        } catch (...) {
            return std::nullopt;
        }
    }
};

} // namespace

std::string json_escape(std::string_view raw) {
    std::string out;
    out.reserve(raw.size() + 2);
    append_quoted(out, raw);
    return out.substr(1, out.size() - 2);
}

void Json::push(Json value) { array_.push_back(std::move(value)); }
void Json::set(std::string key, Json value) { object_.insert_or_assign(std::move(key), std::move(value)); }

const Json* Json::find(std::string_view key) const noexcept {
    const auto it = object_.find(key);
    return it == object_.end() ? nullptr : &it->second;
}

void Json::encode_into(std::string& out) const {
    switch (type_) {
        case JsonType::Null: out += "null"; break;
        case JsonType::Bool: out += bool_ ? "true" : "false"; break;
        case JsonType::Int: out += std::to_string(int_); break;
        case JsonType::Str: append_quoted(out, str_); break;
        case JsonType::Array: {
            out.push_back('[');
            bool first = true;
            for (const auto& item : array_) {
                if (!first) out.push_back(',');
                first = false;
                item.encode_into(out);
            }
            out.push_back(']');
            break;
        }
        case JsonType::Object: {
            out.push_back('{');
            bool first = true;
            for (const auto& [key, value] : object_) {
                if (!first) out.push_back(',');
                first = false;
                append_quoted(out, key);
                out.push_back(':');
                value.encode_into(out);
            }
            out.push_back('}');
            break;
        }
    }
}

std::string Json::encode() const {
    std::string out;
    encode_into(out);
    return out;
}

std::optional<Json> Json::parse(std::string_view text) {
    Parser p{text, 0};
    auto value = p.parse_value(0);
    if (!value) return std::nullopt;
    p.skip_space();
    if (p.pos != text.size()) return std::nullopt;
    return value;
}

} // namespace aster::sync
