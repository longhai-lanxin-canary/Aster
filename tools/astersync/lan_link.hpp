#pragma once

// S3: the first real ILinkTransport implementation. Only inside the SYNC process.
// The REST/mTLS contract from ADR-014 is kept: no plaintext *fallback* path exists;
// certificate handling is still gated on the S1 keystore decision.

#include "lan_socket.hpp"

#include <aster/sync/ilink_transport.hpp>

#include <string>
#include <string_view>

namespace aster::sync::lan {

class LanLinkTransport final : public ILinkTransport {
public:
    TransportKind kind() const noexcept override { return TransportKind::LanMtls; }
    LinkCapabilities capabilities() const noexcept override;
    bool open(std::string_view target) override;
    std::string exchange(std::string_view request) override;
    void close() noexcept override;

    const std::string& last_error() const noexcept { return error_; }
    const std::string& peer() const noexcept { return peer_; }

private:
    Socket socket_;
    std::string peer_;
    std::string error_;
};

} // namespace aster::sync::lan
