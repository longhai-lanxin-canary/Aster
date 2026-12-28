#include <aster/sync/multicast.hpp>

namespace aster::sync {

std::string encode_announcement(const DeviceInfo& device) {
    std::string out{kAnnouncementMagic};
    out += device.encode();
    return out;
}

std::optional<DeviceInfo> decode_announcement(std::string_view datagram) {
    if (datagram.size() <= kAnnouncementMagic.size() ||
        datagram.size() > kMaxAnnouncementBytes ||
        datagram.substr(0, kAnnouncementMagic.size()) != kAnnouncementMagic) {
        return std::nullopt;
    }
    auto device = DeviceInfo::decode(datagram.substr(kAnnouncementMagic.size()));
    if (!device || device->port == 0 || device->fingerprint.empty() || device->alias.empty()) {
        return std::nullopt;
    }
    return device;
}

} // namespace aster::sync
