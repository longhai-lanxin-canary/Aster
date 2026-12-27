#include "lan_link.hpp"

#include <aster/sync/protocol.hpp>

namespace aster::sync::lan {

LinkCapabilities LanLinkTransport::capabilities() const noexcept {
    LinkCapabilities caps;
    caps.bulk = true;
    caps.max_payload = kChunkSize + kMaxJsonBody;
    return caps;
}

bool LanLinkTransport::open(std::string_view target) {
    close();
    std::string ip;
    std::uint16_t port = kDefaultPort;
    if (!split_target(target, &ip, &port)) {
        error_ = "invalid target (expected ipv4:port)";
        return false;
    }
    const Destination dest = make_ipv4(ip, port);
    if (dest.family != AddressFamily::IPv4) {
        error_ = "invalid IPv4 literal (no DNS / hostnames allowed)";
        return false;
    }
    // connect_local() performs the ADR-013 egress check before creating a socket.
    socket_ = connect_local(dest, &error_);
    if (!socket_.valid()) return false;
    peer_ = std::string{target};
    error_.clear();
    return true;
}

std::string LanLinkTransport::exchange(std::string_view request) {
    if (!socket_.valid()) {
        error_ = "link is not open";
        return {};
    }
    if (!send_all(socket_, request, &error_)) return {};
    return receive_http(socket_, &error_);
}

void LanLinkTransport::close() noexcept {
    socket_.close();
    peer_.clear();
    error_.clear();
}

} // namespace aster::sync::lan
