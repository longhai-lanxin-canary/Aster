#pragma once

#include <aster/base/export.hpp>

#include <cstdint>
#include <map>
#include <string>
#include <variant>

namespace aster::model {

/// UDM 属性值：刻意保持精简，复杂结构走 Node 树而非嵌套 variant
using PropertyValue = std::variant<
    bool,
    std::int64_t,
    double,
    std::string>;

/// 属性集合：键名采用 "namespace:local" 形式，例如 "fo:font-size"
class ASTER_API PropertyBag {
public:
    void set(std::string key, PropertyValue value);
    bool erase(std::string_view key);

    const PropertyValue* get(std::string_view key) const noexcept;
    bool contains(std::string_view key) const noexcept;
    std::size_t size() const noexcept { return entries_.size(); }

    template <typename T>
    const T* get_as(std::string_view key) const noexcept {
        const auto* value = get(key);
        return value ? std::get_if<T>(value) : nullptr;
    }

    auto begin() const noexcept { return entries_.begin(); }
    auto end() const noexcept { return entries_.end(); }

private:
    std::map<std::string, PropertyValue, std::less<>> entries_;
};

} // namespace aster::model
