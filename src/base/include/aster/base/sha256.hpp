#pragma once

#include <aster/base/export.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

namespace aster::base {

/// SHA-256 摘要（FIPS 180-4）。纯 C++ 实现，无第三方依赖、无平台分支。
/// 与 tools/compatcheck 的 hashlib.sha256 口径一致，供 CAS 块索引与协议向量校验使用。
struct Sha256Digest {
    std::array<std::uint8_t, 32> bytes{};

    /// 64 字符小写十六进制
    ASTER_API std::string hex() const;
    constexpr bool operator==(const Sha256Digest&) const noexcept = default;
};

ASTER_API Sha256Digest sha256(const std::uint8_t* data, std::size_t size) noexcept;
inline Sha256Digest sha256(std::string_view text) noexcept {
    return sha256(reinterpret_cast<const std::uint8_t*>(text.data()), text.size());
}

} // namespace aster::base
