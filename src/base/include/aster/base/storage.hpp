#pragma once

#include <aster/base/export.hpp>
#include <aster/base/result.hpp>
#include <aster/base/types.hpp>

#include <cstring>
#include <string>
#include <string_view>
#include <vector>

namespace aster::base {

using ByteBuffer = std::vector<Byte>;

/// 非拥有字节视图，用于 Preserve Bag 的零拷贝字节保真
struct ByteView {
    const Byte* data{nullptr};
    std::size_t size{0};

    constexpr bool empty() const noexcept { return size == 0; }
    const Byte* begin() const noexcept { return data; }
    const Byte* end() const noexcept { return data + size; }
};

inline ByteView as_bytes(std::string_view s) noexcept {
    return ByteView{reinterpret_cast<const Byte*>(s.data()), s.size()};
}

inline std::string_view as_string(ByteView b) noexcept {
    return std::string_view{reinterpret_cast<const char*>(b.data), b.size};
}

/// 离线存储抽象：只有内存与本地文件系统两类实现，绝无网络后端
class IStorage {
public:
    virtual ~IStorage() = default;
    virtual Result<ByteBuffer> read(std::string_view uri) = 0;
    virtual Result<void> write(std::string_view uri, ByteView bytes) = 0;
};

class ASTER_API MemoryStorage final : public IStorage {
public:
    Result<ByteBuffer> read(std::string_view uri) override;
    Result<void> write(std::string_view uri, ByteView bytes) override;

private:
    std::vector<std::pair<std::string, ByteBuffer>> entries_;
};

/// 字节级等价比较，供 Preserve Bag 往返测试使用
ASTER_API bool bytes_equal(ByteView lhs, ByteView rhs) noexcept;

} // namespace aster::base
