#include "test_framework.hpp"

#include <aster/sync/interface_policy.hpp>

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

using namespace aster;

namespace {

sync::Destination ip(std::string_view text) { return sync::make_ipv4(text, 0); }

sync::InterfaceRecord iface(std::string name, std::string_view addr, std::uint8_t prefix,
                            bool up = true, bool loopback = false) {
    sync::InterfaceRecord r;
    r.name = std::move(name);
    r.address = ip(addr);
    r.prefix_len = prefix;
    r.up = up;
    r.loopback = loopback;
    return r;
}

void test_classification_by_address() {
    using sync::InterfaceKind;
    ASTER_CHECK(sync::classify_interface(iface("lo", "127.0.0.1", 8, true, true)) ==
                InterfaceKind::Loopback);
    ASTER_CHECK(sync::classify_interface(iface("eth0", "192.168.1.20", 24)) ==
                InterfaceKind::PrivateLan);
    ASTER_CHECK(sync::classify_interface(iface("eth0", "10.1.2.3", 8)) ==
                InterfaceKind::PrivateLan);
    ASTER_CHECK(sync::classify_interface(iface("eth0", "172.16.0.1", 12)) ==
                InterfaceKind::PrivateLan);
    ASTER_CHECK(sync::classify_interface(iface("eth0", "172.31.255.1", 16)) ==
                InterfaceKind::PrivateLan);
    ASTER_CHECK(sync::classify_interface(iface("eth0", "172.32.0.1", 16)) ==
                InterfaceKind::Public);
    ASTER_CHECK(sync::classify_interface(iface("eth0", "169.254.7.8", 16)) ==
                InterfaceKind::LinkLocal);
    ASTER_CHECK(sync::classify_interface(iface("eth0", "8.8.8.8", 24)) == InterfaceKind::Public);
    ASTER_CHECK(sync::classify_interface(iface("eth0", "0.0.0.0", 0)) ==
                InterfaceKind::Unspecified);

    sync::InterfaceRecord bluetooth;
    bluetooth.name = "bnep0";
    bluetooth.address.family = sync::AddressFamily::Bluetooth;
    ASTER_CHECK(sync::classify_interface(bluetooth) == InterfaceKind::Unspecified);
}

void test_name_policy_beats_address() {
    using sync::InterfaceKind;
    // 私网地址挂在 VPN / 容器网桥上绝不能被当作 LAN
    ASTER_CHECK(sync::classify_interface(iface("tun0", "192.168.50.2", 24)) == InterfaceKind::Vpn);
    ASTER_CHECK(sync::classify_interface(iface("utun3", "10.8.0.2", 24)) == InterfaceKind::Vpn);
    ASTER_CHECK(sync::classify_interface(iface("wg0", "10.9.0.2", 24)) == InterfaceKind::Vpn);
    ASTER_CHECK(sync::classify_interface(iface("ppp0", "10.10.0.2", 24)) == InterfaceKind::Vpn);
    ASTER_CHECK(sync::classify_interface(iface("Tailscale", "100.64.0.1", 10)) ==
                InterfaceKind::Vpn);
    ASTER_CHECK(sync::classify_interface(iface("TUN0", "10.11.0.2", 24)) == InterfaceKind::Vpn);
    ASTER_CHECK(sync::classify_interface(iface("docker0", "172.17.0.1", 16)) ==
                InterfaceKind::ContainerBridge);
    ASTER_CHECK(sync::classify_interface(iface("br-1a2b3c", "172.18.0.1", 16)) ==
                InterfaceKind::ContainerBridge);
    ASTER_CHECK(sync::classify_interface(iface("veth1234", "169.254.1.1", 16)) ==
                InterfaceKind::ContainerBridge);
    ASTER_CHECK(sync::classify_interface(iface("vEthernet (WSL)", "172.20.0.1", 20)) ==
                InterfaceKind::ContainerBridge);
    ASTER_CHECK(sync::classify_interface(iface("virbr0", "192.168.122.1", 24)) ==
                InterfaceKind::ContainerBridge);
    ASTER_CHECK(sync::classify_interface(iface("bridge0", "192.168.2.1", 24)) ==
                InterfaceKind::ContainerBridge);
    ASTER_CHECK(sync::classify_interface(iface("vmnet8", "192.168.56.1", 24)) ==
                InterfaceKind::ContainerBridge);
    // 真正 LAN 接口不受影响
    ASTER_CHECK(sync::classify_interface(iface("en0", "192.168.1.20", 24)) ==
                InterfaceKind::PrivateLan);
    ASTER_CHECK(sync::classify_interface(iface("enp3s0", "192.168.1.20", 24)) ==
                InterfaceKind::PrivateLan);
}

void test_allow_and_usable() {
    using sync::InterfaceKind;
    ASTER_CHECK(sync::interface_allowed(InterfaceKind::Loopback));
    ASTER_CHECK(sync::interface_allowed(InterfaceKind::PrivateLan));
    ASTER_CHECK(sync::interface_allowed(InterfaceKind::LinkLocal));
    ASTER_CHECK(!sync::interface_allowed(InterfaceKind::Public));
    ASTER_CHECK(!sync::interface_allowed(InterfaceKind::Vpn));
    ASTER_CHECK(!sync::interface_allowed(InterfaceKind::ContainerBridge));
    ASTER_CHECK(!sync::interface_allowed(InterfaceKind::Unspecified));

    ASTER_CHECK(sync::interface_usable(iface("eth0", "192.168.1.20", 24)));
    ASTER_CHECK(sync::interface_usable(iface("lo", "127.0.0.1", 8, true, true)));
    ASTER_CHECK(!sync::interface_usable(iface("eth0", "192.168.1.20", 24, false)));
    ASTER_CHECK(!sync::interface_usable(iface("tun0", "10.8.0.2", 24)));
    ASTER_CHECK(!sync::interface_usable(iface("docker0", "172.17.0.1", 16)));
    ASTER_CHECK(!sync::interface_usable(iface("eth0", "8.8.8.8", 24)));
    ASTER_CHECK(!sync::interface_usable(iface("eth0", "0.0.0.0", 0)));

    sync::InterfaceRecord ipv6;
    ipv6.name = "eth0";
    ipv6.address.family = sync::AddressFamily::IPv6;
    ASTER_CHECK(!sync::interface_usable(ipv6));
}

void test_bind_address_whitelist() {
    std::vector<sync::InterfaceRecord> interfaces{
        iface("lo", "127.0.0.1", 8, true, true),
        iface("eth0", "192.168.1.20", 24),
        iface("docker0", "172.17.0.1", 16),
        iface("tun0", "10.8.0.5", 24),
        iface("wlan0", "8.8.8.8", 24),
        iface("eth1", "192.168.9.9", 24, false),
    };
    ASTER_CHECK(sync::bind_address_allowed(interfaces, ip("127.0.0.1")));
    ASTER_CHECK(sync::bind_address_allowed(interfaces, ip("192.168.1.20")));
    // 环回别名不在接口表中：回退到出口策略（127/8 允许）
    ASTER_CHECK(sync::bind_address_allowed(interfaces, ip("127.0.0.53")));

    ASTER_CHECK(!sync::bind_address_allowed(interfaces, ip("172.17.0.1")));   // docker 网桥
    ASTER_CHECK(!sync::bind_address_allowed(interfaces, ip("10.8.0.5")));     // VPN
    ASTER_CHECK(!sync::bind_address_allowed(interfaces, ip("8.8.8.8")));      // 公网
    ASTER_CHECK(!sync::bind_address_allowed(interfaces, ip("192.168.9.9")));  // 接口 down
    ASTER_CHECK(!sync::bind_address_allowed(interfaces, ip("224.0.0.167")));  // 组播
    ASTER_CHECK(!sync::bind_address_allowed(interfaces, ip("203.0.113.5")));  // 未枚举公网

    sync::Destination ipv6;
    ipv6.family = sync::AddressFamily::IPv6;
    ASTER_CHECK(!sync::bind_address_allowed(interfaces, ipv6));
    sync::Destination unknown;
    ASTER_CHECK(!sync::bind_address_allowed(interfaces, unknown));
}

void test_parse_cidr() {
    sync::Destination net;
    std::uint8_t prefix = 99;
    ASTER_CHECK(sync::parse_cidr("192.168.1.0/24", &net, &prefix));
    ASTER_CHECK(net.bytes[0] == 192 && net.bytes[1] == 168 && net.bytes[2] == 1 &&
                net.bytes[3] == 0 && prefix == 24);
    ASTER_CHECK(sync::parse_cidr("10.0.0.0/8", &net, &prefix) && prefix == 8);
    ASTER_CHECK(sync::parse_cidr("172.16.5.4", &net, &prefix) && prefix == 32 &&
                net.bytes[0] == 172 && net.bytes[3] == 4);
    ASTER_CHECK(sync::parse_cidr("127.0.0.0/30", &net, &prefix) && prefix == 30);
    ASTER_CHECK(sync::parse_cidr("0.0.0.0/0", &net, &prefix) && prefix == 0);

    ASTER_CHECK(!sync::parse_cidr("", &net, &prefix));
    ASTER_CHECK(!sync::parse_cidr("192.168.1.0/33", &net, &prefix));
    ASTER_CHECK(!sync::parse_cidr("192.168.1.0/", &net, &prefix));
    ASTER_CHECK(!sync::parse_cidr("192.168.1.0/2a", &net, &prefix));
    ASTER_CHECK(!sync::parse_cidr("192.168.1.0/-1", &net, &prefix));
    ASTER_CHECK(!sync::parse_cidr("192.168.1.0/24/8", &net, &prefix));
    ASTER_CHECK(!sync::parse_cidr("999.1.1.1/24", &net, &prefix));
    ASTER_CHECK(!sync::parse_cidr("192.168.1.0/24", nullptr, &prefix));
    ASTER_CHECK(!sync::parse_cidr("192.168.1.0/24", &net, nullptr));
}

void test_subnet_hosts() {
    const auto hosts = sync::subnet_hosts(ip("192.168.1.0"), 24, 53317, 254);
    ASTER_CHECK(hosts.size() == 254);
    ASTER_CHECK(hosts.front().bytes[2] == 1 && hosts.front().bytes[3] == 1);
    ASTER_CHECK(hosts.back().bytes[2] == 1 && hosts.back().bytes[3] == 254);
    ASTER_CHECK(hosts.front().port == 53317 && hosts.front().family == sync::AddressFamily::IPv4);

    const auto slash30 = sync::subnet_hosts(ip("192.168.1.0"), 30, 0, 254);
    ASTER_CHECK(slash30.size() == 2);
    ASTER_CHECK(slash30[0].bytes[3] == 1 || slash30[1].bytes[3] == 2);

    const auto slash29 = sync::subnet_hosts(ip("192.168.1.8"), 29, 0, 254);
    ASTER_CHECK(slash29.size() == 6);
    ASTER_CHECK(slash29.front().bytes[3] == 9 && slash29.back().bytes[3] == 14);

    const auto slash31 = sync::subnet_hosts(ip("192.168.1.4"), 31, 0, 254);
    ASTER_CHECK(slash31.size() == 2);
    ASTER_CHECK(slash31[0].bytes[3] == 4 && slash31[1].bytes[3] == 5);

    const auto slash32 = sync::subnet_hosts(ip("192.168.1.7"), 32, 0, 254);
    ASTER_CHECK(slash32.size() == 1 && slash32[0].bytes[3] == 7);

    // 限制：不接受比 /24 更宽的网段，且遵循 limit
    ASTER_CHECK(sync::subnet_hosts(ip("10.0.0.0"), 16, 0, 254).empty());
    ASTER_CHECK(sync::subnet_hosts(ip("10.0.0.0"), 23, 0, 254).empty());
    ASTER_CHECK(sync::subnet_hosts(ip("127.0.0.0"), 30, 0, 1).size() == 1);
    ASTER_CHECK(sync::subnet_hosts(ip("127.0.0.0"), 30, 0, 0).empty());

    sync::Destination unknown;
    ASTER_CHECK(sync::subnet_hosts(unknown, 24, 0, 254).empty());
}

void test_same_subnet() {
    ASTER_CHECK(sync::same_subnet(ip("192.168.1.10"), 24, ip("192.168.1.200")));
    ASTER_CHECK(!sync::same_subnet(ip("192.168.1.10"), 24, ip("192.168.2.1")));
    ASTER_CHECK(sync::same_subnet(ip("172.16.0.10"), 12, ip("172.31.255.1")));
    ASTER_CHECK(!sync::same_subnet(ip("172.16.0.10"), 12, ip("172.32.0.1")));
    ASTER_CHECK(sync::same_subnet(ip("192.168.1.10"), 32, ip("192.168.1.10")));
    ASTER_CHECK(!sync::same_subnet(ip("192.168.1.10"), 32, ip("192.168.1.11")));

    sync::Destination unknown;
    ASTER_CHECK(!sync::same_subnet(ip("192.168.1.10"), 24, unknown));
    ASTER_CHECK(!sync::same_subnet(unknown, 24, ip("192.168.1.10")));
}

void test_pick_advertise_address() {
    {
        const std::vector<sync::InterfaceRecord> interfaces{
            iface("lo", "127.0.0.1", 8, true, true),
            iface("tun0", "10.8.0.2", 24),
            iface("docker0", "172.17.0.1", 16),
            iface("wlan0", "169.254.3.4", 16),
            iface("eth0", "192.168.1.20", 24),
            iface("eth1", "192.168.9.9", 24, false),
        };
        const auto picked = sync::pick_advertise_address(interfaces);
        ASTER_CHECK(picked.has_value());
        if (picked) ASTER_CHECK(picked->bytes[0] == 192 && picked->bytes[3] == 20);
    }
    {
        const std::vector<sync::InterfaceRecord> interfaces{
            iface("lo", "127.0.0.1", 8, true, true),
            iface("eth0", "169.254.7.8", 16),
        };
        const auto picked = sync::pick_advertise_address(interfaces);
        ASTER_CHECK(picked.has_value());
        if (picked) ASTER_CHECK(picked->bytes[0] == 169);
    }
    {
        const std::vector<sync::InterfaceRecord> interfaces{
            iface("lo", "127.0.0.1", 8, true, true),
        };
        const auto picked = sync::pick_advertise_address(interfaces);
        ASTER_CHECK(picked.has_value());
        if (picked) ASTER_CHECK(picked->bytes[0] == 127);
    }
    {
        const std::vector<sync::InterfaceRecord> interfaces{
            iface("tun0", "10.8.0.2", 24),
            iface("docker0", "172.17.0.1", 16),
            iface("wlan0", "8.8.8.8", 24),
            iface("eth0", "192.168.1.20", 24, false),
        };
        ASTER_CHECK(!sync::pick_advertise_address(interfaces).has_value());
    }
    {
        const std::vector<sync::InterfaceRecord> interfaces{
            iface("eth0", "192.168.1.20", 24),
            iface("eth1", "10.0.0.5", 8),
        };
        const auto picked = sync::pick_advertise_address(interfaces);
        ASTER_CHECK(picked.has_value());
        if (picked) ASTER_CHECK(picked->bytes[0] == 192);
    }
}

} // namespace

void register_interface_policy_tests() {
    ASTER_CASE("sync S4: interface classification by address", test_classification_by_address);
    ASTER_CASE("sync S4: interface name policy beats address", test_name_policy_beats_address);
    ASTER_CASE("sync S4: interface allow and usability", test_allow_and_usable);
    ASTER_CASE("sync S4: bind address whitelist rejects VPN / container / public",
               test_bind_address_whitelist);
    ASTER_CASE("sync S4: CIDR parsing", test_parse_cidr);
    ASTER_CASE("sync S4: subnet host enumeration is bounded", test_subnet_hosts);
    ASTER_CASE("sync S4: same-subnet matching", test_same_subnet);
    ASTER_CASE("sync S4: advertise address preference", test_pick_advertise_address);
}
