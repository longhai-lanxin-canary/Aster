#pragma once

// S3 LAN transport bearer: the only place in the repository that calls socket APIs.
// It lives in the SYNC process (ADR-013), never in the document core. Egress is
// evaluated before connect() and every accepted peer is checked as well.

#include <aster/sync/egress_policy.hpp>

#include <cstdint>
#include <string>
#include <string_view>

namespace aster::sync::lan {

#ifdef _WIN32
using NativeSocket = std::uintptr_t;   // SOCKET (UINT_PTR)
inline constexpr NativeSocket kInvalidSocket = ~static_cast<NativeSocket>(0);
#else
using NativeSocket = int;
inline constexpr NativeSocket kInvalidSocket = -1;
#endif

class Socket {
public:
    Socket() = default;
    explicit Socket(NativeSocket fd) noexcept : fd_(fd) {}
    ~Socket();
    Socket(Socket&& other) noexcept;
    Socket& operator=(Socket&& other) noexcept;
    Socket(const Socket&) = delete;
    Socket& operator=(const Socket&) = delete;

    NativeSocket get() const noexcept { return fd_; }
    bool valid() const noexcept { return fd_ != kInvalidSocket; }
    void close() noexcept;

private:
    NativeSocket fd_{kInvalidSocket};
};

/// Winsock startup / cleanup; no-op on POSIX.
bool init_stack() noexcept;
void shutdown_stack() noexcept;

/// Parse "ipv4:port" (or "ipv4" with the default protocol port). No DNS, no hostnames.
bool split_target(std::string_view target, std::string* ip, std::uint16_t* port) noexcept;

/// Deny before connect(): evaluate_egress() must allow the destination.
Socket connect_local(const Destination& dest, std::string* error);

/// Connect with a bounded timeout (used by discovery probes); same egress gate.
Socket connect_local_timeout(const Destination& dest, int timeout_ms, std::string* error);

/// Bind only to an explicitly supplied local address; public / VPN interfaces are refused.
Socket listen_local(const Destination& bind, std::string* error);

/// Accept one connection and check the peer against the same egress policy.
Socket accept_local(const Socket& listener, Destination* peer, std::string* error);

bool send_all(const Socket& socket, std::string_view bytes, std::string* error);

/// Read one complete HTTP/1.1 message (headers + Content-Length body), with bounded size.
std::string receive_http(const Socket& socket, std::string* error);

} // namespace aster::sync::lan
