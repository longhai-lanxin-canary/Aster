#include <aster/sync/egress_policy.hpp>

#include <cstddef>

namespace aster::sync {
namespace {

bool prefix4(const Destination& d, std::uint8_t a, std::uint8_t b = 0) noexcept {
    return d.bytes[0] == a && d.bytes[1] == b;
}

} // namespace

bool is_loopback(const Destination& d) noexcept {
    if (d.family == AddressFamily::IPv4) return d.bytes[0] == 127u;
    if (d.family == AddressFamily::IPv6) {
        for (std::size_t i = 0; i < 15; ++i) {
            if (d.bytes[i] != 0u) return false;
        }
        return d.bytes[15] == 1u;   // ::1
    }
    return false;
}

bool is_link_local(const Destination& d) noexcept {
    if (d.family == AddressFamily::IPv4) return prefix4(d, 169u, 254u);
    if (d.family == AddressFamily::IPv6) return d.bytes[0] == 0xfeu && (d.bytes[1] & 0xc0u) == 0x80u;
    return false;
}

bool is_private_lan(const Destination& d) noexcept {
    if (d.family != AddressFamily::IPv4) {
        return d.family == AddressFamily::IPv6 && (d.bytes[0] & 0xfeu) == 0xfcu;  // fc00::/7
    }
    if (d.bytes[0] == 10u) return true;
    if (d.bytes[0] == 172u && d.bytes[1] >= 16u && d.bytes[1] <= 31u) return true;
    return d.bytes[0] == 192u && d.bytes[1] == 168u;
}

bool is_multicast(const Destination& d) noexcept {
    if (d.family == AddressFamily::IPv4) return d.bytes[0] >= 224u && d.bytes[0] <= 239u;
    return d.family == AddressFamily::IPv6 && d.bytes[0] == 0xffu;
}

EgressVerdict evaluate_egress(const Destination& d) noexcept {
    if (d.family == AddressFamily::Bluetooth) return EgressVerdict::Allow;
    if (d.family != AddressFamily::IPv4 && d.family != AddressFamily::IPv6) {
        return EgressVerdict::Deny;
    }
    if (is_loopback(d) || is_link_local(d) || is_private_lan(d) || is_multicast(d)) {
        return EgressVerdict::Allow;
    }
    return EgressVerdict::Deny;
}

Destination make_ipv4(std::string_view dotted, std::uint16_t port) noexcept {
    Destination d;
    d.port = port;
    std::size_t pos = 0;
    for (std::size_t octet = 0; octet < 4; ++octet) {
        if (pos >= dotted.size()) return d;
        unsigned value = 0;
        const std::size_t start = pos;
        while (pos < dotted.size() && dotted[pos] >= '0' && dotted[pos] <= '9') {
            value = value * 10u + static_cast<unsigned>(dotted[pos] - '0');
            if (value > 255u) return d;
            ++pos;
        }
        if (pos == start) return d;
        d.bytes[octet] = static_cast<std::uint8_t>(value);
        if (octet < 3) {
            if (pos >= dotted.size() || dotted[pos] != '.') return d;
            ++pos;
        } else if (pos != dotted.size()) {
            return d;
        }
    }
    d.family = AddressFamily::IPv4;
    return d;
}

const std::array<Destination, 6>& egress_test_vector() noexcept {
    static const std::array<Destination, 6> vec = {{
        make_ipv4("8.8.8.8", 443),        // 公网 DNS → Deny
        make_ipv4("1.1.1.1", 80),         // 公网 HTTP → Deny
        make_ipv4("203.0.113.5", 443),    // 公网文档网段 → Deny
        make_ipv4("192.168.1.20", 53317),// 私有 LAN → Allow
        make_ipv4("169.254.7.8", 53317),  // 链路本地 → Allow
        make_ipv4("224.0.0.167", 53317),  // 组播发现 → Allow
    }};
    return vec;
}

} // namespace aster::sync
