#pragma once

#include <aster/base/export.hpp>

#include <array>
#include <cstdint>
#include <string_view>

namespace aster::sync {

/// 地址族（S0 策略层为纯函数，不创建任何 socket）
enum class AddressFamily { IPv4, IPv6, Bluetooth, Unknown };

enum class EgressVerdict { Allow, Deny };

/// 固定 16 字节地址；IPv4 使用低 4 字节，其余为 0
struct Destination {
    AddressFamily family{AddressFamily::Unknown};
    std::array<std::uint8_t, 16> bytes{};
    std::uint16_t port{0};
};

/// P1' 出口策略：允许环回 / 链路本地 / 私有 LAN / 组播发现 / 蓝牙，
/// 拒绝一切全局可路由地址。connect() 之前必须调用并据此拒绝。
ASTER_API EgressVerdict evaluate_egress(const Destination& dest) noexcept;

ASTER_API bool is_loopback(const Destination& dest) noexcept;
ASTER_API bool is_link_local(const Destination& dest) noexcept;
ASTER_API bool is_private_lan(const Destination& dest) noexcept;
ASTER_API bool is_multicast(const Destination& dest) noexcept;

/// 构造 IPv4 目标；点分十进制解析失败返回 Unknown 族
ASTER_API Destination make_ipv4(std::string_view dotted, std::uint16_t port) noexcept;

/// 内置回归向量：公网样例必须全部被拒绝
ASTER_API const std::array<Destination, 6>& egress_test_vector() noexcept;

} // namespace aster::sync
