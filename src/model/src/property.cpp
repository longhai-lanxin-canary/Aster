#include <aster/model/property.hpp>

namespace aster::model {

void PropertyBag::set(std::string key, PropertyValue value) {
    entries_[std::move(key)] = std::move(value);
}

bool PropertyBag::erase(std::string_view key) {
    const auto it = entries_.find(key);
    if (it == entries_.end()) {
        return false;
    }
    entries_.erase(it);
    return true;
}

const PropertyValue* PropertyBag::get(std::string_view key) const noexcept {
    const auto it = entries_.find(key);
    return it == entries_.end() ? nullptr : &it->second;
}

bool PropertyBag::contains(std::string_view key) const noexcept {
    return entries_.find(key) != entries_.end();
}

} // namespace aster::model
