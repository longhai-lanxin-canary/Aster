#pragma once

// S3 LAN transport bearer: the only place in the repository that calls socket APIs.
// It lives in the SYNC process (ADR-013), never in the document core. Egress is
// evaluated before connect() and every accepted peer is checked as well.

#include <aster/sync/egress_policy.hpp>
#include <aster/sync/protocol.hpp>

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

namespace aster::sync::lan {

/// Upper bound for one HTTP/1.1 message, shared by the plaintext and TLS readers.
inline constexpr std::size_t kMaxHttpMessageBytes = kMaxJsonBody * 2u;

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

/// Receive one raw chunk (used by the native TLS handshake pump).
bool receive_some(const Socket& socket, std::string* bytes, std::string* error);

/// Parse Content-Length from an HTTP header block; returns kMaxMessageBytes + 1 on overflow.
std::size_t parse_content_length(std::string_view head) noexcept;

/// UDP multicast discovery (ADR-014 baseline). All four functions are opt-in and bounded:
/// the sender is tied to a whitelisted local interface, the listener joins the group on that
/// interface only for the duration of an explicit discovery window. No ambient listening.
Socket multicast_sender(const Destination& local, std::string* error);
bool multicast_send(const Socket& socket, const Destination& group,
                    std::string_view payload, std::string* error);
Socket multicast_listener(const Destination& local, const Destination& group,
                          int timeout_ms, std::string* error);
std::string multicast_receive(const Socket& socket, Destination* peer, std::string* error);

} // namespace aster::sync::lan
