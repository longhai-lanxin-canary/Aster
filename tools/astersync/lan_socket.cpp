#include "lan_socket.hpp"

#include "lan_interface.hpp"

#include <aster/sync/interface_policy.hpp>
#include <aster/sync/multicast.hpp>
#include <aster/sync/protocol.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <cerrno>
#include <fcntl.h>
#include <netinet/in.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>
#endif

namespace aster::sync::lan {
namespace {

constexpr int kIoTimeoutSeconds = 5;
constexpr std::size_t kRecvSlice = 8192u;

int last_error() noexcept {
#ifdef _WIN32
    return WSAGetLastError();
#else
    return errno;
#endif
}

std::string error_text(std::string_view what, int code) {
    return std::string{what} + " (errno " + std::to_string(code) + ")";
}

void close_native(NativeSocket fd) noexcept {
    if (fd == kInvalidSocket) return;
#ifdef _WIN32
    (void)closesocket(static_cast<SOCKET>(fd));
#else
    (void)::close(static_cast<int>(fd));
#endif
}

void set_timeouts(NativeSocket fd) noexcept {
#ifdef _WIN32
    const DWORD ms = static_cast<DWORD>(kIoTimeoutSeconds * 1000);
    (void)setsockopt(static_cast<SOCKET>(fd), SOL_SOCKET, SO_RCVTIMEO,
                     reinterpret_cast<const char*>(&ms), static_cast<int>(sizeof(ms)));
    (void)setsockopt(static_cast<SOCKET>(fd), SOL_SOCKET, SO_SNDTIMEO,
                     reinterpret_cast<const char*>(&ms), static_cast<int>(sizeof(ms)));
#else
    timeval tv{};
    tv.tv_sec = kIoTimeoutSeconds;
    tv.tv_usec = 0;
    (void)setsockopt(static_cast<int>(fd), SOL_SOCKET, SO_RCVTIMEO, &tv,
                     static_cast<socklen_t>(sizeof(tv)));
    (void)setsockopt(static_cast<int>(fd), SOL_SOCKET, SO_SNDTIMEO, &tv,
                     static_cast<socklen_t>(sizeof(tv)));
#endif
}

std::uint32_t packed_ipv4(const Destination& dest) noexcept {
    return (static_cast<std::uint32_t>(dest.bytes[0]) << 24u) |
           (static_cast<std::uint32_t>(dest.bytes[1]) << 16u) |
           (static_cast<std::uint32_t>(dest.bytes[2]) << 8u) |
           static_cast<std::uint32_t>(dest.bytes[3]);
}

sockaddr_in make_addr(const Destination& dest) noexcept {
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(dest.port);
    addr.sin_addr.s_addr = htonl(packed_ipv4(dest));
    return addr;
}

Destination from_addr(const sockaddr_in& addr) noexcept {
    Destination dest;
    dest.family = AddressFamily::IPv4;
    const std::uint32_t raw = ntohl(addr.sin_addr.s_addr);
    dest.bytes[0] = static_cast<std::uint8_t>((raw >> 24u) & 0xffu);
    dest.bytes[1] = static_cast<std::uint8_t>((raw >> 16u) & 0xffu);
    dest.bytes[2] = static_cast<std::uint8_t>((raw >> 8u) & 0xffu);
    dest.bytes[3] = static_cast<std::uint8_t>(raw & 0xffu);
    dest.port = ntohs(addr.sin_port);
    return dest;
}

} // namespace

std::size_t parse_content_length(std::string_view head) noexcept {
    constexpr std::string_view key = "content-length:";
    std::size_t line = 0;
    while (line < head.size()) {
        const std::size_t end = head.find("\r\n", line);
        const std::size_t stop = end == std::string_view::npos ? head.size() : end;
        std::string lower;
        lower.reserve(stop - line);
        for (std::size_t i = line; i < stop; ++i) {
            const char c = head[i];
            lower.push_back(c >= 'A' && c <= 'Z' ? static_cast<char>(c + ('a' - 'A')) : c);
        }
        if (lower.compare(0, key.size(), key) == 0) {
            std::size_t pos = key.size();
            while (pos < lower.size() && (lower[pos] == ' ' || lower[pos] == '\t')) ++pos;
            std::size_t value = 0;
            bool digits = false;
            for (; pos < lower.size() && lower[pos] >= '0' && lower[pos] <= '9'; ++pos) {
                digits = true;
                value = value * 10u + static_cast<std::size_t>(lower[pos] - '0');
                if (value > kMaxHttpMessageBytes) return kMaxHttpMessageBytes + 1u;
            }
            return digits ? value : kMaxHttpMessageBytes + 1u;
        }
        if (end == std::string_view::npos) break;
        line = end + 2;
    }
    return 0;
}

Socket::~Socket() { close(); }

Socket::Socket(Socket&& other) noexcept : fd_(other.fd_) { other.fd_ = kInvalidSocket; }

Socket& Socket::operator=(Socket&& other) noexcept {
    if (this != &other) {
        close();
        fd_ = other.fd_;
        other.fd_ = kInvalidSocket;
    }
    return *this;
}

void Socket::close() noexcept {
    close_native(fd_);
    fd_ = kInvalidSocket;
}

bool init_stack() noexcept {
#ifdef _WIN32
    WSADATA data{};
    return WSAStartup(MAKEWORD(2, 2), &data) == 0;
#else
    return true;
#endif
}

void shutdown_stack() noexcept {
#ifdef _WIN32
    (void)WSACleanup();
#endif
}

bool split_target(std::string_view target, std::string* ip, std::uint16_t* port) noexcept {
    if (ip == nullptr || port == nullptr || target.empty()) return false;
    const std::size_t colon = target.rfind(':');
    std::string_view host = target;
    unsigned parsed_port = kDefaultPort;
    if (colon != std::string_view::npos) {
        host = target.substr(0, colon);
        const std::string_view text = target.substr(colon + 1);
        if (text.empty()) return false;
        unsigned value = 0;
        for (const char c : text) {
            if (c < '0' || c > '9') return false;
            value = value * 10u + static_cast<unsigned>(c - '0');
            if (value > 65535u) return false;
        }
        parsed_port = value;
    }
    if (host.empty()) return false;
    const Destination check = make_ipv4(host, static_cast<std::uint16_t>(parsed_port));
    if (check.family != AddressFamily::IPv4) return false;
    *ip = std::string{host};
    *port = static_cast<std::uint16_t>(parsed_port);
    return true;
}

Socket connect_local(const Destination& dest, std::string* error) {
    if (dest.family != AddressFamily::IPv4 || evaluate_egress(dest) != EgressVerdict::Allow) {
        if (error != nullptr) *error = "egress denied: not a local IPv4 destination";
        return {};
    }
#ifdef _WIN32
    const SOCKET fd = ::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
#else
    const int fd = ::socket(AF_INET, SOCK_STREAM, 0);
#endif
    if (static_cast<NativeSocket>(fd) == kInvalidSocket) {
        if (error != nullptr) *error = error_text("socket() failed", last_error());
        return {};
    }
    Socket socket{static_cast<NativeSocket>(fd)};
    set_timeouts(socket.get());
    const sockaddr_in addr = make_addr(dest);
    const int rc = ::connect(
#ifdef _WIN32
        static_cast<SOCKET>(socket.get()),
#else
        static_cast<int>(socket.get()),
#endif
        reinterpret_cast<const sockaddr*>(&addr), static_cast<int>(sizeof(addr)));
    if (rc != 0) {
        if (error != nullptr) *error = error_text("connect() failed", last_error());
        return {};
    }
    return socket;
}

Socket connect_local_timeout(const Destination& dest, int timeout_ms, std::string* error) {
    if (dest.family != AddressFamily::IPv4 || evaluate_egress(dest) != EgressVerdict::Allow) {
        if (error != nullptr) *error = "egress denied: not a local IPv4 destination";
        return {};
    }
    if (timeout_ms <= 0) return connect_local(dest, error);
#ifdef _WIN32
    const SOCKET fd = ::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
#else
    const int fd = ::socket(AF_INET, SOCK_STREAM, 0);
#endif
    if (static_cast<NativeSocket>(fd) == kInvalidSocket) {
        if (error != nullptr) *error = error_text("socket() failed", last_error());
        return {};
    }
    Socket socket{static_cast<NativeSocket>(fd)};
#ifdef _WIN32
    u_long nonblocking = 1;
    const long ioctl_enable = static_cast<long>(FIONBIO);
    (void)::ioctlsocket(static_cast<SOCKET>(socket.get()), ioctl_enable, &nonblocking);
#else
    const int flags = ::fcntl(static_cast<int>(socket.get()), F_GETFL, 0);
    (void)::fcntl(static_cast<int>(socket.get()), F_SETFL, flags | O_NONBLOCK);
#endif
    const sockaddr_in addr = make_addr(dest);
#ifdef _WIN32
    const int rc = ::connect(static_cast<SOCKET>(socket.get()),
                             reinterpret_cast<const sockaddr*>(&addr),
                             static_cast<int>(sizeof(addr)));
    const bool pending = rc != 0 && WSAGetLastError() == WSAEWOULDBLOCK;
#else
    const int rc = ::connect(static_cast<int>(socket.get()),
                             reinterpret_cast<const sockaddr*>(&addr),
                             static_cast<int>(sizeof(addr)));
    const bool pending = rc != 0 && (errno == EINPROGRESS || errno == EWOULDBLOCK);
#endif
    if (rc != 0 && !pending) {
        if (error != nullptr) *error = error_text("connect() failed", last_error());
        return {};
    }
    if (pending) {
        timeval tv{};
        tv.tv_sec = static_cast<long>(timeout_ms / 1000);
        tv.tv_usec = static_cast<long>(timeout_ms % 1000) * 1000L;
#ifdef _WIN32
        fd_set writefds;
        fd_set exceptfds;
        FD_ZERO(&writefds);
        FD_ZERO(&exceptfds);
        FD_SET(static_cast<SOCKET>(socket.get()), &writefds);
        FD_SET(static_cast<SOCKET>(socket.get()), &exceptfds);
        const int ready = ::select(0, nullptr, &writefds, &exceptfds, &tv);
#else
        fd_set writefds;
        FD_ZERO(&writefds);
        FD_SET(static_cast<int>(socket.get()), &writefds);
        const int ready =
            ::select(static_cast<int>(socket.get()) + 1, nullptr, &writefds, nullptr, &tv);
#endif
        if (ready <= 0) {
            if (error != nullptr) {
                *error = ready == 0 ? "connect() timed out"
                                    : error_text("select() failed", last_error());
            }
            return {};
        }
        int so_error = 0;
#ifdef _WIN32
        int len = static_cast<int>(sizeof(so_error));
        const int opt_rc = ::getsockopt(static_cast<SOCKET>(socket.get()), SOL_SOCKET, SO_ERROR,
                                        reinterpret_cast<char*>(&so_error), &len);
#else
        socklen_t len = static_cast<socklen_t>(sizeof(so_error));
        const int opt_rc = ::getsockopt(static_cast<int>(socket.get()), SOL_SOCKET, SO_ERROR,
                                        &so_error, &len);
#endif
        if (opt_rc != 0 || so_error != 0) {
            if (error != nullptr) {
                *error = error_text("connect() failed", opt_rc != 0 ? last_error() : so_error);
            }
            return {};
        }
    }
#ifdef _WIN32
    u_long blocking = 0;
    const long ioctl_disable = static_cast<long>(FIONBIO);
    (void)::ioctlsocket(static_cast<SOCKET>(socket.get()), ioctl_disable, &blocking);
#else
    (void)::fcntl(static_cast<int>(socket.get()), F_SETFL, flags);
#endif
    set_timeouts(socket.get());
    return socket;
}

Socket listen_local(const Destination& bind, std::string* error) {
    if (bind.family != AddressFamily::IPv4 || is_multicast(bind) ||
        evaluate_egress(bind) != EgressVerdict::Allow) {
        if (error != nullptr) *error = "bind denied: not an allowed local interface";
        return {};
    }
    std::string enum_error;
    const auto interfaces = enumerate_interfaces(&enum_error);
    if (!enum_error.empty()) {
        if (error != nullptr) *error = "bind denied: cannot enumerate local interfaces";
        return {};
    }
    if (!bind_address_allowed(interfaces, bind)) {
        if (error != nullptr) {
            *error = "bind denied: interface is not whitelisted "
                     "(VPN / container bridge / public)";
        }
        return {};
    }
#ifdef _WIN32
    const SOCKET fd = ::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
#else
    const int fd = ::socket(AF_INET, SOCK_STREAM, 0);
#endif
    if (static_cast<NativeSocket>(fd) == kInvalidSocket) {
        if (error != nullptr) *error = error_text("socket() failed", last_error());
        return {};
    }
    Socket socket{static_cast<NativeSocket>(fd)};
    set_timeouts(socket.get());
#ifdef _WIN32
    const char reuse = 1;
    (void)setsockopt(static_cast<SOCKET>(socket.get()), SOL_SOCKET, SO_REUSEADDR, &reuse,
                     static_cast<int>(sizeof(reuse)));
#else
    const int reuse = 1;
    (void)setsockopt(static_cast<int>(socket.get()), SOL_SOCKET, SO_REUSEADDR, &reuse,
                     static_cast<socklen_t>(sizeof(reuse)));
#endif
    const sockaddr_in addr = make_addr(bind);
    if (::bind(
#ifdef _WIN32
            static_cast<SOCKET>(socket.get()),
#else
            static_cast<int>(socket.get()),
#endif
            reinterpret_cast<const sockaddr*>(&addr), static_cast<int>(sizeof(addr))) != 0 ||
        ::listen(
#ifdef _WIN32
            static_cast<SOCKET>(socket.get()),
#else
            static_cast<int>(socket.get()),
#endif
            4) != 0) {
        if (error != nullptr) *error = error_text("bind()/listen() failed", last_error());
        return {};
    }
    return socket;
}

Socket accept_local(const Socket& listener, Destination* peer, std::string* error) {
    sockaddr_in addr{};
#ifdef _WIN32
    int len = static_cast<int>(sizeof(addr));
    const SOCKET fd = ::accept(static_cast<SOCKET>(listener.get()),
                               reinterpret_cast<sockaddr*>(&addr), &len);
#else
    socklen_t len = static_cast<socklen_t>(sizeof(addr));
    const int fd = ::accept(static_cast<int>(listener.get()),
                            reinterpret_cast<sockaddr*>(&addr), &len);
#endif
    if (static_cast<NativeSocket>(fd) == kInvalidSocket) {
        const int code = last_error();
#ifdef _WIN32
        const bool timed_out = code == WSAETIMEDOUT || code == WSAEWOULDBLOCK;
#else
        const bool timed_out = code == EAGAIN || code == EWOULDBLOCK;
#endif
        if (error != nullptr) *error = timed_out ? "" : error_text("accept() failed", code);
        return {};
    }
    Socket socket{static_cast<NativeSocket>(fd)};
    const Destination remote = from_addr(addr);
    set_timeouts(socket.get());
    if (evaluate_egress(remote) != EgressVerdict::Allow) {
        if (error != nullptr) *error = "peer denied: not a local address";
        return {};   // socket closes via RAII
    }
    if (peer != nullptr) *peer = remote;
    return socket;
}

bool send_all(const Socket& socket, std::string_view bytes, std::string* error) {
    std::size_t sent = 0;
    while (sent < bytes.size()) {
        const std::size_t remaining = bytes.size() - sent;
        const std::size_t slice = remaining < kRecvSlice ? remaining : kRecvSlice;
        const auto* chunk = bytes.data() + static_cast<std::ptrdiff_t>(sent);
#ifdef _WIN32
        const int flags = 0;
        const SOCKET fd = static_cast<SOCKET>(socket.get());
        const int sent_now = ::send(fd, chunk, static_cast<int>(slice), flags);
#else
        const int flags = MSG_NOSIGNAL;
        const int fd = static_cast<int>(socket.get());
        const ssize_t sent_now = ::send(fd, chunk, slice, flags);
#endif
        const std::int64_t n = static_cast<std::int64_t>(sent_now);
        if (n <= 0) {
            if (error != nullptr) *error = error_text("send() failed", last_error());
            return false;
        }
        sent += static_cast<std::size_t>(n);
    }
    return true;
}

std::string receive_http(const Socket& socket, std::string* error) {
    std::string raw;
    std::size_t expected = 0;
    std::size_t header_end = std::string::npos;
    std::array<char, kRecvSlice> buffer{};
    while (raw.size() < kMaxHttpMessageBytes) {
#ifdef _WIN32
        const SOCKET fd = static_cast<SOCKET>(socket.get());
#else
        const int fd = static_cast<int>(socket.get());
#endif
        const std::int64_t n = static_cast<std::int64_t>(
            ::recv(fd, buffer.data(), static_cast<int>(buffer.size()), 0));
        if (n <= 0) {
            if (error != nullptr) *error = n == 0 ? "peer closed" : error_text("recv() failed", last_error());
            return {};
        }
        raw.append(buffer.data(), static_cast<std::size_t>(n));   // NOLINT: n > 0 above
        if (header_end == std::string::npos) {
            const std::size_t pos = raw.find("\r\n\r\n");
            if (pos != std::string::npos) {
                header_end = pos + 4u;
                expected = header_end + parse_content_length(raw.substr(0, header_end));
                if (expected > kMaxHttpMessageBytes) {
                    if (error != nullptr) *error = "message exceeds bounded size";
                    return {};
                }
            }
        }
        if (header_end != std::string::npos && raw.size() >= expected) break;
    }
    if (header_end == std::string::npos || raw.size() < expected) {
        if (error != nullptr) *error = "incomplete HTTP message";
        return {};
    }
    return raw.substr(0, expected);
}

namespace {

bool local_interface_allowed(const Destination& local, std::string* error) {
    if (local.family != AddressFamily::IPv4 || is_multicast(local) ||
        evaluate_egress(local) != EgressVerdict::Allow) {
        if (error != nullptr) *error = "multicast: local address is not an allowed IPv4 interface";
        return false;
    }
    std::string enum_error;
    const auto interfaces = enumerate_interfaces(&enum_error);
    if (!enum_error.empty() || !bind_address_allowed(interfaces, local)) {
        if (error != nullptr) {
            *error = "multicast: interface is not whitelisted (VPN / container bridge / public)";
        }
        return false;
    }
    return true;
}

Socket make_udp_socket(std::string* error) {
#ifdef _WIN32
    const SOCKET fd = ::socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
#else
    const int fd = ::socket(AF_INET, SOCK_DGRAM, 0);
#endif
    if (static_cast<NativeSocket>(fd) == kInvalidSocket) {
        if (error != nullptr) *error = error_text("socket() failed", last_error());
        return {};
    }
    return Socket{static_cast<NativeSocket>(fd)};
}

template <typename T>
bool set_ip_opt(const Socket& socket, int option, T value, std::string_view what,
                std::string* error) {
#ifdef _WIN32
    const char* ptr = reinterpret_cast<const char*>(&value);
    const int len = static_cast<int>(sizeof(value));
    const int rc = ::setsockopt(static_cast<SOCKET>(socket.get()), IPPROTO_IP, option, ptr, len);
#else
    const int rc = ::setsockopt(static_cast<int>(socket.get()), IPPROTO_IP, option,
                                &value, static_cast<socklen_t>(sizeof(value)));
#endif
    if (rc != 0) {
        if (error != nullptr) *error = error_text(what, last_error());
        return false;
    }
    return true;
}

} // namespace

Socket multicast_sender(const Destination& local, std::string* error) {
    if (!local_interface_allowed(local, error)) return {};
    Socket socket = make_udp_socket(error);
    if (!socket.valid()) return {};
    // TTL=1 keeps announcements on the local link; LOOP=1 makes loopback self-check possible.
    // Winsock expects a DWORD for these two options, POSIX a single byte.
#ifdef _WIN32
    const DWORD ttl = 1u, loop = 1u;
#else
    const unsigned char ttl = 1u, loop = 1u;
#endif
    if (!set_ip_opt(socket, IP_MULTICAST_TTL, ttl, "IP_MULTICAST_TTL failed", error) ||
        !set_ip_opt(socket, IP_MULTICAST_LOOP, loop, "IP_MULTICAST_LOOP failed", error)) {
        return {};
    }
    in_addr iface{};
    iface.s_addr = htonl(packed_ipv4(local));
    if (!set_ip_opt(socket, IP_MULTICAST_IF, iface, "IP_MULTICAST_IF failed", error)) return {};
    set_timeouts(socket.get());
    return socket;
}

bool multicast_send(const Socket& socket, const Destination& group,
                    std::string_view payload, std::string* error) {
    if (!is_multicast(group) || evaluate_egress(group) != EgressVerdict::Allow ||
        payload.empty() || payload.size() > kMaxAnnouncementBytes) {
        if (error != nullptr) *error = "multicast: invalid group or oversized announcement";
        return false;
    }
    const sockaddr_in addr = make_addr(group);
    const std::int64_t length = static_cast<std::int64_t>(payload.size());
    const std::int64_t sent = static_cast<std::int64_t>(::sendto(
#ifdef _WIN32
        static_cast<SOCKET>(socket.get()),
#else
        static_cast<int>(socket.get()),
#endif
        payload.data(),
#ifdef _WIN32
        static_cast<int>(length),
#else
        static_cast<std::size_t>(length),
#endif
        0, reinterpret_cast<const sockaddr*>(&addr),
        static_cast<int>(sizeof(addr))));
    if (sent != length) {
        if (error != nullptr) *error = error_text("sendto() failed", last_error());
        return false;
    }
    return true;
}

Socket multicast_listener(const Destination& local, const Destination& group,
                          int timeout_ms, std::string* error) {
    if (!local_interface_allowed(local, error)) return {};
    if (!is_multicast(group) || evaluate_egress(group) != EgressVerdict::Allow ||
        timeout_ms <= 0 || timeout_ms > 30000) {
        if (error != nullptr) *error = "multicast: invalid group or discovery window";
        return {};
    }
    Socket socket = make_udp_socket(error);
    if (!socket.valid()) return {};
#ifdef _WIN32
    const char reuse = 1;
    (void)::setsockopt(static_cast<SOCKET>(socket.get()), SOL_SOCKET, SO_REUSEADDR, &reuse,
                       static_cast<int>(sizeof(reuse)));
#else
    const int reuse = 1;
    (void)::setsockopt(static_cast<int>(socket.get()), SOL_SOCKET, SO_REUSEADDR, &reuse,
                       static_cast<socklen_t>(sizeof(reuse)));
#endif
    // Bind the discovery port only; membership is scoped to the whitelisted interface,
    // so no group traffic from other interfaces is accepted.
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(group.port);
    addr.sin_addr.s_addr = htonl(INADDR_ANY);
    if (::bind(
#ifdef _WIN32
            static_cast<SOCKET>(socket.get()),
#else
            static_cast<int>(socket.get()),
#endif
            reinterpret_cast<const sockaddr*>(&addr), static_cast<int>(sizeof(addr))) != 0) {
        if (error != nullptr) *error = error_text("bind() failed", last_error());
        return {};
    }
    ip_mreq mreq{};
    mreq.imr_multiaddr.s_addr = htonl(packed_ipv4(group));
    mreq.imr_interface.s_addr = htonl(packed_ipv4(local));
    if (!set_ip_opt(socket, IP_ADD_MEMBERSHIP, mreq, "IP_ADD_MEMBERSHIP failed", error)) return {};
#ifdef _WIN32
    const DWORD ms = static_cast<DWORD>(timeout_ms);
    (void)::setsockopt(static_cast<SOCKET>(socket.get()), SOL_SOCKET, SO_RCVTIMEO,
                       reinterpret_cast<const char*>(&ms), static_cast<int>(sizeof(ms)));
#else
    timeval tv{};
    tv.tv_sec = timeout_ms / 1000;
    tv.tv_usec = (timeout_ms % 1000) * 1000;
    (void)::setsockopt(static_cast<int>(socket.get()), SOL_SOCKET, SO_RCVTIMEO, &tv,
                       static_cast<socklen_t>(sizeof(tv)));
#endif
    return socket;
}

std::string multicast_receive(const Socket& socket, Destination* peer, std::string* error) {
    std::array<char, kMaxAnnouncementBytes + 1u> buffer{};
    sockaddr_in from{};
#ifdef _WIN32
    int from_len = static_cast<int>(sizeof(from));
    const SOCKET fd = static_cast<SOCKET>(socket.get());
    const std::int64_t n = static_cast<std::int64_t>(
        ::recvfrom(fd, buffer.data(), static_cast<int>(buffer.size()), 0,
                   reinterpret_cast<sockaddr*>(&from), &from_len));
#else
    socklen_t from_len = static_cast<socklen_t>(sizeof(from));
    const int fd = static_cast<int>(socket.get());
    const std::int64_t n = static_cast<std::int64_t>(
        ::recvfrom(fd, buffer.data(), static_cast<int>(buffer.size()), 0,
                   reinterpret_cast<sockaddr*>(&from), &from_len));
#endif
    if (n <= 0) {
        const int code = last_error();
#ifdef _WIN32
        const bool timed_out = code == WSAETIMEDOUT || code == WSAEWOULDBLOCK;
#else
        const bool timed_out = code == EAGAIN || code == EWOULDBLOCK;
#endif
        if (error != nullptr) {
            *error = timed_out ? "" : error_text("recvfrom() failed", code);
        }
        return {};
    }
    const std::size_t size = static_cast<std::size_t>(n);
    if (size > kMaxAnnouncementBytes) {
        if (error != nullptr) *error = "multicast: oversized datagram discarded";
        return {};
    }
    Destination remote = from_addr(from);
    if (evaluate_egress(remote) != EgressVerdict::Allow) {
        if (error != nullptr) *error = "multicast: peer denied (not a local address)";
        return {};
    }
    if (peer != nullptr) *peer = remote;
    return std::string{buffer.data(), size};
}

bool receive_some(const Socket& socket, std::string* bytes, std::string* error) {
    if (bytes == nullptr) return false;
    bytes->clear();
    std::array<char, kRecvSlice> buffer{};
#ifdef _WIN32
    const SOCKET fd = static_cast<SOCKET>(socket.get());
#else
    const int fd = static_cast<int>(socket.get());
#endif
    const std::int64_t n = static_cast<std::int64_t>(
        ::recv(fd, buffer.data(), static_cast<int>(buffer.size()), 0));
    if (n <= 0) {
        if (error != nullptr) *error = n == 0 ? "peer closed" : error_text("recv() failed", last_error());
        return false;
    }
    bytes->append(buffer.data(), static_cast<std::size_t>(n));
    return true;
}

} // namespace aster::sync::lan
