#include <aster/base/storage.hpp>

namespace aster::base {

Result<ByteBuffer> MemoryStorage::read(std::string_view uri) {
    for (const auto& [key, value] : entries_) {
        if (key == uri) {
            return value;
        }
    }
    return Error::make(ErrorCode::NotFound, "memory uri not found: " + std::string(uri));
}

Result<void> MemoryStorage::write(std::string_view uri, ByteView bytes) {
    const auto data = bytes.data;
    const auto size = bytes.size;
    for (auto& [key, value] : entries_) {
        if (key == uri) {
            value.assign(data, data + size);
            return {};
        }
    }
    ByteBuffer buffer;
    buffer.assign(data, data + size);
    entries_.emplace_back(std::string(uri), std::move(buffer));
    return {};
}

bool bytes_equal(ByteView lhs, ByteView rhs) noexcept {
    if (lhs.size != rhs.size) {
        return false;
    }
    if (lhs.size == 0) {
        return true;
    }
    return std::memcmp(lhs.data, rhs.data, lhs.size) == 0;
}

} // namespace aster::base
