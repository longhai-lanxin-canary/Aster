#include "lan_interface.hpp"

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#include <iphlpapi.h>
#else
#include <ifaddrs.h>
#include <net/if.h>
#include <netinet/in.h>
#include <sys/socket.h>
#endif

namespace aster::sync::lan {
namespace {

#ifndef _WIN32
std::uint8_t prefix_from_mask(std::uint32_t mask) noexcept {
    std::uint8_t bits = 0;
    for (int i = 31; i >= 0; --i) {
        if ((mask & (1u << static_cast<unsigned>(i))) == 0u) break;
        ++bits;
    }
    return bits;
}
#endif

Destination destination_from_u32(std::uint32_t value) noexcept {
    Destination d;
    d.family = AddressFamily::IPv4;
    d.port = 0;
    d.bytes[0] = static_cast<std::uint8_t>((value >> 24u) & 0xffu);
    d.bytes[1] = static_cast<std::uint8_t>((value >> 16u) & 0xffu);
    d.bytes[2] = static_cast<std::uint8_t>((value >> 8u) & 0xffu);
    d.bytes[3] = static_cast<std::uint8_t>(value & 0xffu);
    return d;
}

#ifdef _WIN32
std::string wide_to_utf8(const wchar_t* wide) {
    if (wide == nullptr || wide[0] == L'\0') return {};
    const int needed = ::WideCharToMultiByte(CP_UTF8, 0, wide, -1, nullptr, 0, nullptr, nullptr);
    if (needed <= 1) return {};
    std::string out(static_cast<std::size_t>(needed - 1), '\0');
    (void)::WideCharToMultiByte(CP_UTF8, 0, wide, -1, out.data(), needed - 1, nullptr, nullptr);
    return out;
}
#endif

} // namespace

std::vector<InterfaceRecord> enumerate_interfaces(std::string* error) {
    std::vector<InterfaceRecord> out;
#ifdef _WIN32
    ULONG size = 16384u;
    std::vector<unsigned char> buffer(size);
    const ULONG flags = GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER;
    ULONG rc = ::GetAdaptersAddresses(
        AF_INET, flags, nullptr,
        reinterpret_cast<PIP_ADAPTER_ADDRESSES>(buffer.data()), &size);
    if (rc == ERROR_BUFFER_OVERFLOW) {
        buffer.resize(size);
        rc = ::GetAdaptersAddresses(
            AF_INET, flags, nullptr,
            reinterpret_cast<PIP_ADAPTER_ADDRESSES>(buffer.data()), &size);
    }
    if (rc != NO_ERROR) {
        if (error != nullptr) *error = "GetAdaptersAddresses failed";
        return out;
    }
    const auto* head = reinterpret_cast<const IP_ADAPTER_ADDRESSES*>(buffer.data());
    for (const IP_ADAPTER_ADDRESSES* adapter = head; adapter != nullptr; adapter = adapter->Next) {
        for (const IP_ADAPTER_UNICAST_ADDRESS* unicast = adapter->FirstUnicastAddress;
             unicast != nullptr; unicast = unicast->Next) {
            if (unicast->Address.lpSockaddr == nullptr ||
                unicast->Address.lpSockaddr->sa_family != AF_INET) {
                continue;
            }
            InterfaceRecord record;
            record.name = wide_to_utf8(adapter->FriendlyName);
            const auto* sin = reinterpret_cast<const sockaddr_in*>(unicast->Address.lpSockaddr);
            record.address = destination_from_u32(ntohl(sin->sin_addr.s_addr));
            record.prefix_len = unicast->OnLinkPrefixLength > 32u
                ? static_cast<std::uint8_t>(32u)
                : static_cast<std::uint8_t>(unicast->OnLinkPrefixLength);
            record.up = adapter->OperStatus == IfOperStatusUp;
            record.loopback = adapter->IfType == IF_TYPE_SOFTWARE_LOOPBACK;
            out.push_back(std::move(record));
        }
    }
#else
    ifaddrs* list = nullptr;
    if (::getifaddrs(&list) != 0) {
        if (error != nullptr) *error = "getifaddrs failed";
        return out;
    }
    for (const ifaddrs* it = list; it != nullptr; it = it->ifa_next) {
        if (it->ifa_addr == nullptr || it->ifa_addr->sa_family != AF_INET) continue;
        InterfaceRecord record;
        record.name = it->ifa_name != nullptr ? it->ifa_name : "";
        const auto* sin = reinterpret_cast<const sockaddr_in*>(it->ifa_addr);
        record.address = destination_from_u32(ntohl(sin->sin_addr.s_addr));
        std::uint32_t mask = 0xffffffffu;
        if (it->ifa_netmask != nullptr && it->ifa_netmask->sa_family == AF_INET) {
            const auto* m = reinterpret_cast<const sockaddr_in*>(it->ifa_netmask);
            mask = ntohl(m->sin_addr.s_addr);
        }
        record.prefix_len = prefix_from_mask(mask);
        record.up = (it->ifa_flags & IFF_UP) != 0;
        record.loopback = (it->ifa_flags & IFF_LOOPBACK) != 0;
        out.push_back(std::move(record));
    }
    ::freeifaddrs(list);
#endif
    if (error != nullptr) error->clear();
    return out;
}

} // namespace aster::sync::lan
