#pragma once

#include <aster/base/export.hpp>

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace aster::sync {

/// 极小确定性 JSON 编解码器。
/// 键按字典序输出、无空白、整数十进制、字符串最小转义；编解码不含任何平台分支，
/// 用于保证 U1「三平台同一套线协议」（CI 用 protocol-vector 校验一致性）。
enum class JsonType { Null, Bool, Int, Str, Array, Object };

class ASTER_API Json {
public:
    Json() = default;
    static Json null_value() { return Json{JsonType::Null}; }
    static Json boolean_value(bool v) { Json j{JsonType::Bool}; j.bool_ = v; return j; }
    static Json int_value(std::int64_t v) { Json j{JsonType::Int}; j.int_ = v; return j; }
    static Json string_value(std::string v) { Json j{JsonType::Str}; j.str_ = std::move(v); return j; }
    static Json array_value() { return Json{JsonType::Array}; }
    static Json object_value() { return Json{JsonType::Object}; }

    JsonType type() const noexcept { return type_; }
    bool as_bool() const noexcept { return bool_; }
    std::int64_t as_int() const noexcept { return int_; }
    const std::string& as_string() const noexcept { return str_; }
    const std::vector<Json>& as_array() const noexcept { return array_; }
    const std::map<std::string, Json, std::less<>>& as_object() const noexcept { return object_; }

    void push(Json value);
    void set(std::string key, Json value);
    const Json* find(std::string_view key) const noexcept;

    /// 确定性序列化：键按字典序、无空白、固定转义
    std::string encode() const;
    static std::optional<Json> parse(std::string_view text);

private:
    explicit Json(JsonType t) : type_(t) {}
    void encode_into(std::string& out) const;

    JsonType type_{JsonType::Null};
    bool bool_{false};
    std::int64_t int_{0};
    std::string str_;
    std::vector<Json> array_;
    std::map<std::string, Json, std::less<>> object_;
};

/// 转义 JSON 字符串内容（不含两侧引号）
ASTER_API std::string json_escape(std::string_view raw);

} // namespace aster::sync
