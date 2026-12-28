#pragma once

// UDP multicast announcement wire format (LocalSend-style discovery).
// Pure data layer: no socket, no platform branch, so the announcement encoding is
// identical on Windows / macOS / Linux (U1). The magic prefix prevents accidental
// parsing of unrelated datagrams on the shared discovery port.

#include <aster/base/export.hpp>
#include <aster/sync/protocol.hpp>

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>

namespace aster::sync {

inline constexpr std::string_view kAnnouncementMagic = "ASTER/1\n";
inline constexpr std::size_t kMaxAnnouncementBytes = 4096u;
inline constexpr std::uint16_t kMulticastPort = kDefaultPort;   // 53317, shared with LAN REST

/// Encode a DeviceInfo into one bounded datagram. Reuses the existing U1 DTO
/// (alias / fingerprint / version / port / protocol / announce ...).
ASTER_API std::string encode_announcement(const DeviceInfo& device);

/// Validate magic, size, protocol version and port; reject any malformed datagram.
ASTER_API std::optional<DeviceInfo> decode_announcement(std::string_view datagram);

} // namespace aster::sync
