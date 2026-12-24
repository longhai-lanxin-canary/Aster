#include <aster/format/preserve_bag.hpp>

namespace aster::format {

base::Result<void> PreserveBag::add(PreserveEntry entry) {
    if (entry.key.empty()) {
        return base::Error::make(base::ErrorCode::InvalidArgument, "preserve entry key is empty");
    }
    entry.checksum = fnv1a64(base::ByteView{entry.raw_bytes.data(), entry.raw_bytes.size()});
    if (entries_.contains(entry.key)) {
        return base::Error::make(base::ErrorCode::AlreadyExists,
                                 "preserve entry already exists: " + entry.key);
    }
    entries_.emplace(entry.key, std::move(entry));
    return {};
}

const PreserveEntry* PreserveBag::find(std::string_view key) const noexcept {
    const auto it = entries_.find(key);
    return it == entries_.end() ? nullptr : &it->second;
}

bool PreserveBag::verify_integrity() const noexcept {
    for (const auto& [key, entry] : entries_) {
        const base::ByteView view{entry.raw_bytes.data(), entry.raw_bytes.size()};
        if (fnv1a64(view) != entry.checksum) {
            return false;
        }
    }
    return true;
}

std::size_t PreserveBag::total_bytes() const noexcept {
    std::size_t total = 0;
    for (const auto& [key, entry] : entries_) {
        total += entry.raw_bytes.size();
    }
    return total;
}

std::uint64_t PreserveBag::fnv1a64(base::ByteView bytes) noexcept {
    constexpr std::uint64_t offset_basis = 14695981039346656037ULL;
    constexpr std::uint64_t prime = 1099511628211ULL;
    std::uint64_t hash = offset_basis;
    for (std::size_t i = 0; i < bytes.size; ++i) {
        hash ^= static_cast<std::uint64_t>(std::to_integer<unsigned char>(bytes.data[i]));
        hash *= prime;
    }
    return hash;
}

} // namespace aster::format
