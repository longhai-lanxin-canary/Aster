#pragma once

#include <aster/base/export.hpp>
#include <aster/base/types.hpp>

#include <optional>
#include <source_location>
#include <string>
#include <utility>
#include <variant>

namespace aster::base {

struct Error {
    ErrorCode code{ErrorCode::Internal};
    std::string message;
    std::string where;

    static Error make(ErrorCode c, std::string msg,
                      const std::source_location& loc = std::source_location::current()) {
        return Error{c, std::move(msg), std::string(loc.function_name())};
    }
};

/// 无异常错误传播：所有跨层接口统一使用 Result
template <typename T>
class Result {
public:
    Result(T value) : data_(std::move(value)) {}            // NOLINT(google-explicit-constructor)
    Result(Error error) : data_(std::move(error)) {}        // NOLINT(google-explicit-constructor)

    bool has_value() const noexcept { return std::holds_alternative<T>(data_); }
    explicit operator bool() const noexcept { return has_value(); }

    T& value() & { return std::get<T>(data_); }
    const T& value() const& { return std::get<T>(data_); }
    T&& value() && { return std::move(std::get<T>(data_)); }

    const Error& error() const& { return std::get<Error>(data_); }

    T value_or(T fallback) const& { return has_value() ? value() : std::move(fallback); }

private:
    std::variant<T, Error> data_;
};

template <>
class Result<void> {
public:
    Result() = default;
    Result(Error error) : error_(std::move(error)) {}       // NOLINT(google-explicit-constructor)

    bool has_value() const noexcept { return !error_.has_value(); }
    explicit operator bool() const noexcept { return has_value(); }

    const Error& error() const& { return *error_; }

private:
    std::optional<Error> error_;
};

} // namespace aster::base
