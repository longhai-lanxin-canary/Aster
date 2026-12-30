// ADR-014: Linux BlueZ Classic RFCOMM OOB adapter.
// Uses the kernel AF_BLUETOOTH / BTPROTO_RFCOMM address family directly so no
// bluez development headers or user-space daemon are required at build time.
// A Bluetooth adapter and a paired/ discoverable remote device are required at runtime.

#include "bluetooth_oob.hpp"

#include <aster/base/sha256.hpp>

#include <array>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>
#include <string>
#include <string_view>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

namespace aster::sync::platform {
namespace {

constexpr int kAfBluetooth = 31;
constexpr int kBtProtoRfcomm = 3;
constexpr std::size_t kRfcommSockaddrBytes = 10u; // sa_family(2) + bdaddr(6) + channel(1) + pad(1)

struct ScopedFd {
    int fd{-1};
    explicit ScopedFd(int value) : fd(value) {}
    ~ScopedFd() { if (fd >= 0) ::close(fd); }
    ScopedFd(const ScopedFd&) = delete;
    ScopedFd& operator=(const ScopedFd&) = delete;
};

bool parse_bdaddr(std::string_view text, std::array<std::uint8_t, 6u>* out) {
    if (text == "any") {
        out->fill(0u);
        return true;
    }
    if (text.size() != 17u) return false;
    std::array<std::uint8_t, 6u> bytes{};
    for (std::size_t i = 0; i < 6u; ++i) {
        const std::size_t pos = i * 3u;
        if (i + 1u < 6u && text[pos + 2u] != ':') return false;
        int value = 0;
        for (std::size_t n = 0; n < 2u; ++n) {
            const char c = text[pos + n];
            int digit = -1;
            if (c >= '0' && c <= '9') digit = c - '0';
            else if (c >= 'a' && c <= 'f') digit = c - 'a' + 10;
            else if (c >= 'A' && c <= 'F') digit = c - 'A' + 10;
            if (digit < 0) return false;
            value = value * 16 + digit;
        }
        bytes[i] = static_cast<std::uint8_t>(value);
    }
    // BlueZ bdaddr_t stores the BD_ADDR in little-endian byte order.
    for (std::size_t i = 0; i < 6u; ++i) {
        (*out)[i] = bytes[5u - i];
    }
    return true;
}

std::array<unsigned char, kRfcommSockaddrBytes> make_rfcomm_addr(
    const std::array<std::uint8_t, 6u>& bdaddr, unsigned channel) {
    std::array<unsigned char, kRfcommSockaddrBytes> raw{};
    raw[0] = static_cast<unsigned char>(kAfBluetooth & 0xff);
    raw[1] = 0u;
    for (std::size_t i = 0; i < 6u; ++i) {
        raw[2u + i] = bdaddr[i];
    }
    raw[8] = static_cast<unsigned char>(channel & 0xffu);
    return raw;
}

bool apply_timeout(int fd, int timeout_ms) {
    timeval tv{};
    tv.tv_sec = timeout_ms / 1000;
    tv.tv_usec = (timeout_ms % 1000) * 1000;
    return ::setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv) == 0 &&
           ::setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv) == 0;
}

bool write_frame(int fd, std::string_view frame, std::string* error) {
    std::string packet{frame};
    packet.push_back('\n');
    std::size_t offset = 0u;
    while (offset < packet.size()) {
        const ssize_t n = ::send(fd, packet.data() + offset, packet.size() - offset, 0);
        if (n <= 0) {
            *error = n < 0 ? std::string{"RFCOMM send failed: "} + std::strerror(errno)
                           : "RFCOMM peer closed during send";
            return false;
        }
        offset += static_cast<std::size_t>(n);
    }
    return true;
}

bool read_frame(int fd, std::string* out, std::string* error) {
    out->clear();
    while (out->size() <= kOobMaxFrameBytes) {
        char c = 0;
        const ssize_t n = ::recv(fd, &c, 1u, 0);
        if (n <= 0) {
            *error = n < 0 ? std::string{"RFCOMM recv failed: "} + std::strerror(errno)
                           : "RFCOMM peer closed before end of OOB frame";
            return false;
        }
        if (c == '\n') return !out->empty();
        out->push_back(c);
    }
    *error = "RFCOMM OOB frame exceeds maximum size";
    return false;
}

bool run_exchange(int fd, ITlsBackend& tls, std::string_view device_id,
                  std::string_view alias, OobResult* out, std::string* error) {
    TlsIdentity identity;
    if (!tls.ensure_identity(device_id, alias, &identity, error)) return false;
    const std::string nonce = make_oob_nonce();
    const OobRead receive = [fd](std::string* frame, std::string* err) {
        return read_frame(fd, frame, err);
    };
    const OobWrite send = [fd](std::string_view frame, std::string* err) {
        return write_frame(fd, frame, err);
    };
    return exchange_oob_frames(receive, send, identity, nonce, out, error);
}

class BlueZRfcommBackend final : public IBluetoothOobBackend {
public:
    std::string backend_name() const noexcept override { return "bluez-rfcomm"; }

    bool serve_once(const std::string& bind_address, unsigned channel, ITlsBackend& tls,
                    std::string_view device_id, std::string_view alias, int timeout_ms,
                    OobResult* out, std::string* error) override {
        std::array<std::uint8_t, 6u> bdaddr{};
        if (!parse_bdaddr(bind_address, &bdaddr) || channel == 0u || channel > 30u) {
            *error = "invalid RFCOMM bind address or channel (1..30)";
            return false;
        }
        const int fd = ::socket(kAfBluetooth, SOCK_STREAM, kBtProtoRfcomm);
        if (fd < 0) {
            *error = std::string{"Bluetooth RFCOMM socket unavailable: "} + std::strerror(errno);
            return false;
        }
        ScopedFd listener{fd};
        if (!apply_timeout(fd, timeout_ms)) {
            *error = "RFCOMM setsockopt failed";
            return false;
        }
        const auto raw = make_rfcomm_addr(bdaddr, channel);
        if (::bind(fd, reinterpret_cast<const sockaddr*>(raw.data()),
                   static_cast<socklen_t>(raw.size())) != 0) {
            *error = std::string{"RFCOMM bind failed: "} + std::strerror(errno);
            return false;
        }
        if (::listen(fd, 1) != 0) {
            *error = std::string{"RFCOMM listen failed: "} + std::strerror(errno);
            return false;
        }
        std::array<unsigned char, kRfcommSockaddrBytes> peer_addr{};
        socklen_t peer_len = static_cast<socklen_t>(peer_addr.size());
        const int accepted = ::accept(fd, reinterpret_cast<sockaddr*>(peer_addr.data()), &peer_len);
        if (accepted < 0) {
            *error = std::string{"RFCOMM accept failed: "} + std::strerror(errno);
            return false;
        }
        ScopedFd connection{accepted};
        if (!apply_timeout(accepted, timeout_ms)) {
            *error = "RFCOMM setsockopt failed on accepted connection";
            return false;
        }
        return run_exchange(accepted, tls, device_id, alias, out, error);
    }

    bool connect_once(const std::string& remote_address, unsigned channel, ITlsBackend& tls,
                      std::string_view device_id, std::string_view alias, int timeout_ms,
                      OobResult* out, std::string* error) override {
        std::array<std::uint8_t, 6u> bdaddr{};
        if (!parse_bdaddr(remote_address, &bdaddr) || remote_address == "any" ||
            channel == 0u || channel > 30u) {
            *error = "invalid RFCOMM remote address or channel (1..30)";
            return false;
        }
        const int fd = ::socket(kAfBluetooth, SOCK_STREAM, kBtProtoRfcomm);
        if (fd < 0) {
            *error = std::string{"Bluetooth RFCOMM socket unavailable: "} + std::strerror(errno);
            return false;
        }
        ScopedFd connection{fd};
        if (!apply_timeout(fd, timeout_ms)) {
            *error = "RFCOMM setsockopt failed";
            return false;
        }
        const auto raw = make_rfcomm_addr(bdaddr, channel);
        if (::connect(fd, reinterpret_cast<const sockaddr*>(raw.data()),
                      static_cast<socklen_t>(raw.size())) != 0) {
            *error = std::string{"RFCOMM connect failed: "} + std::strerror(errno);
            return false;
        }
        return run_exchange(fd, tls, device_id, alias, out, error);
    }
};

} // namespace

std::unique_ptr<IBluetoothOobBackend> make_bluetooth_oob_backend() {
    return std::make_unique<BlueZRfcommBackend>();
}

} // namespace aster::sync::platform
