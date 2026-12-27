#include <aster/sync/interface_policy.hpp>

#include <cstddef>

namespace aster::sync {
namespace {

char lower_ascii(char c) noexcept {
    return (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c;
}

bool starts_with_ci(std::string_view name, std::string_view prefix) noexcept {
    if (name.size() < prefix.size()) return false;
    for (std::size_t i = 0; i < prefix.size(); ++i) {
        if (lower_ascii(name[i]) != lower_ascii(prefix[i])) return false;
    }
    return true;
}

bool contains_ci(std::string_view name, std::string_view needle) noexcept {
    if (needle.empty() || name.size() < needle.size()) return false;
    for (std::size_t i = 0; i + needle.size() <= name.size(); ++i) {
        bool match = true;
        for (std::size_t j = 0; j < needle.size(); ++j) {
            if (lower_ascii(name[i + j]) != lower_ascii(needle[j])) {
                match = false;
                break;
            }
        }
        if (match) return true;
    }
    return false;
}

bool looks_like_vpn(std::string_view name) noexcept {
    static constexpr std::string_view prefixes[] = {
        "tun", "tap", "wg", "ppp", "utun", "ipsec", "zt", "gpd", "wgcf", "ham"};
    for (const auto prefix : prefixes) {
        if (starts_with_ci(name, prefix)) return true;
    }
    static constexpr std::string_view needles[] = {
        "vpn", "wireguard", "openvpn", "tailscale", "nordlynx", "mullvad", "proton"};
    for (const auto needle : needles) {
        if (contains_ci(name, needle)) return true;
    }
    return false;
}

bool looks_like_container_bridge(std::string_view name) noexcept {
    static constexpr std::string_view prefixes[] = {
        "docker", "veth", "virbr", "vmnet", "vboxnet", "cni", "flannel", "podman",
        "lxcbr", "lxdbr", "cali", "cilium", "br-", "bridge", "vethernet"};
    for (const auto prefix : prefixes) {
        if (starts_with_ci(name, prefix)) return true;
    }
    return contains_ci(name, "docker") || contains_ci(name, "podman");
}

std::uint32_t ipv4_to_u32(const Destination& d) noexcept {
    return (static_cast<std::uint32_t>(d.bytes[0]) << 24u) |
           (static_cast<std::uint32_t>(d.bytes[1]) << 16u) |
           (static_cast<std::uint32_t>(d.bytes[2]) << 8u) |
           static_cast<std::uint32_t>(d.bytes[3]);
}

Destination u32_to_ipv4(std::uint32_t value, std::uint16_t port) noexcept {
    Destination d;
    d.family = AddressFamily::IPv4;
    d.port = port;
    d.bytes[0] = static_cast<std::uint8_t>((value >> 24u) & 0xffu);
    d.bytes[1] = static_cast<std::uint8_t>((value >> 16u) & 0xffu);
    d.bytes[2] = static_cast<std::uint8_t>((value >> 8u) & 0xffu);
    d.bytes[3] = static_cast<std::uint8_t>(value & 0xffu);
    return d;
}

} // namespace

InterfaceKind classify_interface(const InterfaceRecord& record) noexcept {
    if (record.address.family != AddressFamily::IPv4) return InterfaceKind::Unspecified;
    if (looks_like_vpn(record.name)) return InterfaceKind::Vpn;
    if (looks_like_container_bridge(record.name)) return InterfaceKind::ContainerBridge;
    const auto& b = record.address.bytes;
    if (record.loopback || b[0] == 127u) return InterfaceKind::Loopback;
    if (b[0] == 0u && b[1] == 0u && b[2] == 0u && b[3] == 0u) {
        return InterfaceKind::Unspecified;
    }
    if (b[0] == 169u && b[1] == 254u) return InterfaceKind::LinkLocal;
    if (b[0] == 10u || (b[0] == 172u && b[1] >= 16u && b[1] <= 31u) ||
        (b[0] == 192u && b[1] == 168u)) {
        return InterfaceKind::PrivateLan;
    }
    return InterfaceKind::Public;
}

bool interface_allowed(InterfaceKind kind) noexcept {
    return kind == InterfaceKind::Loopback || kind == InterfaceKind::PrivateLan ||
           kind == InterfaceKind::LinkLocal;
}

bool interface_usable(const InterfaceRecord& record) noexcept {
    if (record.address.family != AddressFamily::IPv4) return false;
    if (!record.up) return false;
    return interface_allowed(classify_interface(record));
}

bool bind_address_allowed(const std::vector<InterfaceRecord>& interfaces,
                          const Destination& dest) noexcept {
    if (dest.family != AddressFamily::IPv4) return false;
    if (is_multicast(dest)) return false;
    if (evaluate_egress(dest) != EgressVerdict::Allow) return false;
    for (const auto& iface : interfaces) {
        if (iface.address.family != AddressFamily::IPv4) continue;
        if (iface.address.bytes == dest.bytes) return interface_usable(iface);
    }
    // 未在接口表中出现（例如 127.0.0.0/8 下的环回别名）：出口策略已放行。
    return true;
}

bool parse_cidr(std::string_view text, Destination* network,
                std::uint8_t* prefix_len) noexcept {
    if (network == nullptr || prefix_len == nullptr || text.empty()) return false;
    const std::size_t slash = text.find('/');
    const std::string_view host = slash == std::string_view::npos ? text : text.substr(0, slash);
    Destination parsed = make_ipv4(host, 0);
    if (parsed.family != AddressFamily::IPv4) return false;
    unsigned len = 32u;
    if (slash != std::string_view::npos) {
        const std::string_view digits = text.substr(slash + 1u);
        if (digits.empty() || digits.size() > 2u) return false;
        len = 0;
        for (const char c : digits) {
            if (c < '0' || c > '9') return false;
            len = len * 10u + static_cast<unsigned>(c - '0');
        }
        if (len > 32u) return false;
    }
    *network = parsed;
    *prefix_len = static_cast<std::uint8_t>(len);
    return true;
}

std::vector<Destination> subnet_hosts(const Destination& network,
                                      std::uint8_t prefix_len,
                                      std::uint16_t port,
                                      std::size_t limit) {
    std::vector<Destination> out;
    if (network.family != AddressFamily::IPv4) return out;
    if (prefix_len < 24u || prefix_len > 32u || limit == 0u) return out;
    const std::uint32_t base = ipv4_to_u32(network);
    const std::uint32_t mask =
        prefix_len == 32u ? 0xffffffffu : (0xffffffffu << (32u - prefix_len));
    const std::uint32_t net = base & mask;
    if (prefix_len == 32u) {
        out.push_back(u32_to_ipv4(net, port));
        return out;
    }
    if (prefix_len == 31u) {
        out.push_back(u32_to_ipv4(net, port));
        if (out.size() < limit) out.push_back(u32_to_ipv4(net + 1u, port));
        return out;
    }
    const std::uint32_t broadcast = net | ~mask;
    for (std::uint32_t value = net + 1u; value < broadcast && out.size() < limit; ++value) {
        out.push_back(u32_to_ipv4(value, port));
    }
    return out;
}

bool same_subnet(const Destination& local, std::uint8_t prefix_len,
                 const Destination& candidate) noexcept {
    if (local.family != AddressFamily::IPv4 || candidate.family != AddressFamily::IPv4) {
        return false;
    }
    if (prefix_len > 32u) return false;
    const std::uint32_t mask =
        prefix_len == 0u ? 0u : (0xffffffffu << (32u - prefix_len));
    return (ipv4_to_u32(local) & mask) == (ipv4_to_u32(candidate) & mask);
}

std::optional<Destination> pick_advertise_address(
    const std::vector<InterfaceRecord>& interfaces) noexcept {
    std::optional<Destination> best;
    int best_score = 0;
    for (const auto& iface : interfaces) {
        if (!interface_usable(iface)) continue;
        int score = 0;
        switch (classify_interface(iface)) {
            case InterfaceKind::PrivateLan: score = 3; break;
            case InterfaceKind::LinkLocal: score = 2; break;
            case InterfaceKind::Loopback: score = 1; break;
            default: break;
        }
        if (score > best_score) {
            best_score = score;
            best = iface.address;
        }
    }
    return best;
}

} // namespace aster::sync
