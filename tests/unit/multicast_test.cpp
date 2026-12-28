#include "test_framework.hpp"

#include <aster/sync/egress_policy.hpp>
#include <aster/sync/multicast.hpp>
#include <aster/sync/protocol.hpp>

#include <string>

using namespace aster;

namespace {

void test_announcement_round_trip() {
    sync::DeviceInfo device;
    device.alias = "Aster Desk";
    device.fingerprint = "00112233445566778899aabbccddeeff";
    device.port = 53317;
    const std::string datagram = sync::encode_announcement(device);
    ASTER_CHECK(datagram.rfind(std::string{sync::kAnnouncementMagic}, 0) == 0);
    ASTER_CHECK(datagram.size() <= sync::kMaxAnnouncementBytes);
    ASTER_CHECK(sync::encode_announcement(device) == datagram);
    const auto decoded = sync::decode_announcement(datagram);
    ASTER_CHECK(decoded.has_value());
    ASTER_CHECK(decoded->alias == device.alias);
    ASTER_CHECK(decoded->fingerprint == device.fingerprint);
    ASTER_CHECK(decoded->port == device.port);
    ASTER_CHECK(decoded->version == sync::kProtocolVersion);
}

void test_announcement_rejects_malformed() {
    sync::DeviceInfo device;
    device.alias = "A";
    device.fingerprint = "fp";
    const std::string body = device.encode();
    ASTER_CHECK(!sync::decode_announcement("").has_value());
    ASTER_CHECK(!sync::decode_announcement(sync::kAnnouncementMagic).has_value());
    ASTER_CHECK(!sync::decode_announcement("OTHER/1\n" + body).has_value());
    ASTER_CHECK(!sync::decode_announcement("{\"alias\":\"A\"}").has_value());
    ASTER_CHECK(!sync::decode_announcement(
        std::string{sync::kAnnouncementMagic} + "{\"version\":\"9.9\"}").has_value());
    ASTER_CHECK(!sync::decode_announcement(
        std::string{sync::kAnnouncementMagic} + body +
        std::string(sync::kMaxAnnouncementBytes, 'x')).has_value());
    sync::DeviceInfo no_fingerprint;
    no_fingerprint.alias = "A";
    ASTER_CHECK(!sync::decode_announcement(
        sync::encode_announcement(no_fingerprint)).has_value());
    sync::DeviceInfo zero_port = device;
    zero_port.port = 0;
    ASTER_CHECK(!sync::decode_announcement(
        sync::encode_announcement(zero_port)).has_value());
}

void test_multicast_group_policy() {
    const sync::Destination group =
        sync::make_ipv4(sync::kMulticastGroup, sync::kMulticastPort);
    ASTER_CHECK(group.family == sync::AddressFamily::IPv4);
    ASTER_CHECK(sync::is_multicast(group));
    ASTER_CHECK(sync::evaluate_egress(group) == sync::EgressVerdict::Allow);
    ASTER_CHECK(sync::kMulticastPort == sync::kDefaultPort);
    const sync::Destination public_group = sync::make_ipv4("8.8.8.8", 53317);
    ASTER_CHECK(!sync::is_multicast(public_group));
    ASTER_CHECK(sync::evaluate_egress(public_group) == sync::EgressVerdict::Deny);
}

} // namespace

void register_multicast_tests() {
    ASTER_CASE("sync S4: multicast announcement round-trip", test_announcement_round_trip);
    ASTER_CASE("sync S4: multicast announcement rejects malformed datagrams",
               test_announcement_rejects_malformed);
    ASTER_CASE("sync S4: multicast group egress policy", test_multicast_group_policy);
}
