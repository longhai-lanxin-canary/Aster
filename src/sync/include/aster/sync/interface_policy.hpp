#pragma once

#include <aster/base/export.hpp>
#include <aster/sync/egress_policy.hpp>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace aster::sync {

/// 本机网络接口的用途分类（S4 接口白名单 / S1 发现）。
/// 名称启发式优先于地址段：私网地址如果挂在 VPN / 容器网桥上，绝不会被当作 LAN。
enum class InterfaceKind {
    Loopback,
    PrivateLan,
    LinkLocal,
    Public,
    Vpn,
    ContainerBridge,
    Unspecified,
};

inline constexpr std::string_view interface_kind_name(InterfaceKind kind) noexcept {
    switch (kind) {
        case InterfaceKind::Loopback: return "loopback";
        case InterfaceKind::PrivateLan: return "private-lan";
        case InterfaceKind::LinkLocal: return "link-local";
        case InterfaceKind::Public: return "public";
        case InterfaceKind::Vpn: return "vpn";
        case InterfaceKind::ContainerBridge: return "container-bridge";
        case InterfaceKind::Unspecified: return "unspecified";
    }
    return "unknown";
}

/// 一条 IPv4 接口记录（由平台枚举提供；数据层本身不创建任何 socket）
struct InterfaceRecord {
    std::string name;
    Destination address{};       ///< family 必须是 IPv4
    std::uint8_t prefix_len{0};  ///< 0..32
    bool up{true};
    bool loopback{false};
};

/// 分类：名称启发式（VPN / 容器网桥 / macOS bridge）优先，其次按地址段判断。
ASTER_API InterfaceKind classify_interface(const InterfaceRecord& record) noexcept;

/// 仅 Loopback / PrivateLan / LinkLocal 允许用于同步。
ASTER_API bool interface_allowed(InterfaceKind kind) noexcept;

/// up && IPv4 && interface_allowed(classify_interface(record))
ASTER_API bool interface_usable(const InterfaceRecord& record) noexcept;

/// 监听绑定 / 发现发起前的接口白名单判定：
/// - 必须是 IPv4、非组播、通过出口策略；
/// - 若地址属于某个已枚举接口，该接口必须 usable（VPN / 容器网桥 / 公网一律拒绝）；
/// - 未枚举到的地址（例如 127.0.0.0/8 下的环回别名）回退到出口策略结果。
ASTER_API bool bind_address_allowed(const std::vector<InterfaceRecord>& interfaces,
                                    const Destination& dest) noexcept;

/// 解析 "a.b.c.d" 或 "a.b.c.d/len"；裸地址按 /32 处理。
ASTER_API bool parse_cidr(std::string_view text, Destination* network,
                          std::uint8_t* prefix_len) noexcept;

/// 枚举一个 IPv4 子网中的主机地址（去掉网络地址与广播地址）。
/// 为限制扫描范围，仅接受 /24 或更窄的前缀；/31 返回两个地址，/32 返回自身；
/// 结果数量不超过 limit。不满足条件返回空。
ASTER_API std::vector<Destination> subnet_hosts(const Destination& network,
                                                std::uint8_t prefix_len,
                                                std::uint16_t port,
                                                std::size_t limit = 254u);

/// candidate 与 local 是否处于同一子网（使用 local 的前缀长度）。
ASTER_API bool same_subnet(const Destination& local, std::uint8_t prefix_len,
                           const Destination& candidate) noexcept;

/// 选择对外通告的地址：PrivateLan > LinkLocal > Loopback，跳过不可用接口。
ASTER_API std::optional<Destination> pick_advertise_address(
    const std::vector<InterfaceRecord>& interfaces) noexcept;

} // namespace aster::sync
