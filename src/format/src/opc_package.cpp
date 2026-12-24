#include <aster/format/opc_package.hpp>

#include <algorithm>

namespace aster::format {

base::Result<void> OpcPackage::add_part(OpcPart part) {
    if (part.name.empty()) {
        return base::Error::make(base::ErrorCode::InvalidArgument, "opc part name is empty");
    }
    if (parts_.contains(part.name)) {
        return base::Error::make(base::ErrorCode::AlreadyExists,
                                 "opc part already exists: " + part.name);
    }
    order_.push_back(part.name);
    parts_.emplace(part.name, std::move(part));
    return {};
}

std::vector<const OpcPart*> OpcPackage::ordered_parts() const noexcept {
    std::vector<const OpcPart*> result;
    result.reserve(parts_.size());
    for (const auto& name : order_) {
        const auto it = parts_.find(name);
        if (it != parts_.end()) {
            result.push_back(&it->second);
        }
    }
    return result;
}

const OpcPart* OpcPackage::part(std::string_view name) const noexcept {
    const auto it = parts_.find(name);
    return it == parts_.end() ? nullptr : &it->second;
}

OpcPart* OpcPackage::part(std::string_view name) noexcept {
    const auto it = parts_.find(name);
    return it == parts_.end() ? nullptr : &it->second;
}

bool OpcPackage::contains(std::string_view name) const noexcept {
    return parts_.find(name) != parts_.end();
}

std::size_t OpcPackage::total_bytes() const noexcept {
    std::size_t total = 0;
    for (const auto& [name, part] : parts_) {
        total += part.bytes.size();
    }
    return total;
}

bool OpcPackage::verify_preserved(const PreserveBag& bag) const noexcept {
    for (const auto& [key, entry] : bag) {
        const auto hash_pos = key.find('#');
        if (hash_pos == std::string::npos) {
            return false;
        }
        const auto* p = part(std::string_view{key}.substr(0, hash_pos));
        if (p == nullptr) {
            return false;
        }
        const auto needle = entry.raw_bytes;
        const auto& haystack = p->bytes;
        if (needle.empty()) {
            continue;
        }
        if (needle.size() > haystack.size()) {
            return false;
        }
        const auto it = std::search(haystack.begin(), haystack.end(),
                                    needle.begin(), needle.end());
        if (it == haystack.end()) {
            return false;
        }
    }
    return true;
}

} // namespace aster::format
