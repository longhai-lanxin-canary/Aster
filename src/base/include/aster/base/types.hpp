#pragma once

#include <cstddef>
#include <cstdint>
#include <string_view>

namespace aster::base {

using u8  = std::uint8_t;
using u16 = std::uint16_t;
using u32 = std::uint32_t;
using u64 = std::uint64_t;
using i8  = std::int8_t;
using i16 = std::int16_t;
using i32 = std::int32_t;
using i64 = std::int64_t;
using Byte = std::byte;

/// 文档标识符：稳定、跨会话唯一（当前阶段使用递增 ID 的强类型包装）
struct DocumentId {
    using value_type = u64;
    value_type value{0};
    constexpr bool operator==(const DocumentId&) const noexcept = default;
    constexpr auto operator<=>(const DocumentId&) const noexcept = default;
};

/// 文档内节点标识符
struct NodeId {
    using value_type = u64;
    value_type value{0};
    constexpr bool operator==(const NodeId&) const noexcept = default;
    constexpr auto operator<=>(const NodeId&) const noexcept = default;
};

/// 错误码枚举：跨模块传递，禁止使用裸整数
enum class ErrorCode : u16 {
    Ok = 0,
    InvalidArgument,
    NotFound,
    AlreadyExists,
    UnsupportedFormat,
    CorruptData,
    PreservedOnly,      ///< 节点处于 Preserved 状态，不可编辑
    OutOfMemory,
    Internal,
    OfflineViolation,   ///< 检测到网络访问企图
};

constexpr std::string_view to_string(ErrorCode code) noexcept {
    switch (code) {
        case ErrorCode::Ok:              return "ok";
        case ErrorCode::InvalidArgument: return "invalid_argument";
        case ErrorCode::NotFound:        return "not_found";
        case ErrorCode::AlreadyExists:   return "already_exists";
        case ErrorCode::UnsupportedFormat: return "unsupported_format";
        case ErrorCode::CorruptData:     return "corrupt_data";
        case ErrorCode::PreservedOnly:   return "preserved_only";
        case ErrorCode::OutOfMemory:     return "out_of_memory";
        case ErrorCode::Internal:        return "internal";
        case ErrorCode::OfflineViolation: return "offline_violation";
    }
    return "unknown";
}

} // namespace aster::base
