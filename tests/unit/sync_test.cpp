#include "test_framework.hpp"

#include <aster/base/sha256.hpp>
#include <aster/format/opc_package.hpp>
#include <aster/sync/cas_index.hpp>
#include <aster/sync/egress_policy.hpp>
#include <aster/sync/ilink_transport.hpp>
#include <aster/sync/json.hpp>
#include <aster/sync/prefs_store.hpp>
#include <aster/sync/protocol.hpp>
#include <aster/sync/version_vector.hpp>

#include <string>
#include <string_view>
#include <utility>
#include <vector>

using namespace aster;

namespace {

format::OpcPart make_part(std::string name, base::ByteBuffer bytes) {
    format::OpcPart p;
    p.name = std::move(name);
    p.bytes = std::move(bytes);
    return p;
}

void test_sha256() {
    ASTER_CHECK(base::sha256(std::string_view{""}).hex() ==
               "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
    ASTER_CHECK(base::sha256(std::string_view{"abc"}).hex() ==
               "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
    ASTER_CHECK(base::sha256(std::string_view{"hello world"}).hex() ==
               "b94d27b9934d3e08a52e52d7da7dabfac484efe37a5380ee9088f7ace2efcde9");
    ASTER_CHECK(base::sha256(std::string_view{"abc"}) ==
               base::sha256(std::string_view{"abc"}));
}

void test_deterministic_json() {
    sync::Json obj = sync::Json::object_value();
    obj.set("zeta", sync::Json::boolean_value(true));
    obj.set("alpha", sync::Json::int_value(-12));
    obj.set("mid", sync::Json::string_value("a\"b\\c\n中"));
    ASTER_CHECK(obj.encode() == "{\"alpha\":-12,\"mid\":\"a\\\"b\\\\c\\n中\",\"zeta\":true}");
    auto parsed = sync::Json::parse(obj.encode());
    ASTER_CHECK(parsed.has_value());
    ASTER_CHECK(parsed->encode() == obj.encode());
    const auto* mid = parsed->find("mid");
    ASTER_CHECK(mid != nullptr && mid->as_string() == "a\"b\\c\n中");
    ASTER_CHECK(parsed->find("missing") == nullptr);
    ASTER_CHECK(!sync::Json::parse("{\"a\":1,}").has_value());
    ASTER_CHECK(!sync::Json::parse("{\"a\":1} trailing").has_value());

    sync::Json arr = sync::Json::array_value();
    arr.push(sync::Json::null_value());
    arr.push(sync::Json::int_value(7));
    ASTER_CHECK(arr.encode() == "[null,7]");
    ASTER_CHECK(sync::json_escape("\t\"") == "\\t\\\"");
}

void test_protocol_dto() {
    sync::DeviceInfo d;
    d.alias = "Aster Device";
    d.fingerprint = "aabbccdd";
    d.download = true;
    const std::string encoded = d.encode();
    ASTER_CHECK(encoded.find("\"version\":\"1.0\"") != std::string::npos);
    auto decoded = sync::DeviceInfo::decode(encoded);
    ASTER_CHECK(decoded.has_value());
    ASTER_CHECK(decoded->alias == d.alias && decoded->fingerprint == d.fingerprint);
    ASTER_CHECK(decoded->port == sync::kDefaultPort && decoded->download);
    ASTER_CHECK(!sync::DeviceInfo::decode("{\"version\":\"9.9\"}").has_value());

    sync::PrepareSyncRequest req;
    req.sender_fingerprint = "aabbccdd";
    req.missing_hashes = {"h1", "h2"};
    req.version_vector = {{"A", 3}, {"B", 1}};
    req.pin = "123456";
    auto req2 = sync::PrepareSyncRequest::decode(req.encode());
    ASTER_CHECK(req2.has_value());
    ASTER_CHECK(req2->missing_hashes == req.missing_hashes);
    ASTER_CHECK(req2->version_vector.size() == 2);
    ASTER_CHECK(req2->version_vector[0].first == "A" && req2->version_vector[0].second == 3);
    ASTER_CHECK(req2->pin == "123456");

    sync::PrepareSyncResponse resp;
    resp.session_id = "s-1";
    resp.granted_hashes = {"h1", "h2"};
    resp.tokens = {"t1", "t2"};
    auto resp2 = sync::PrepareSyncResponse::decode(resp.encode());
    ASTER_CHECK(resp2.has_value());
    ASTER_CHECK(resp2->session_id == "s-1" && resp2->tokens.size() == 2);
    ASTER_CHECK(!sync::PrepareSyncResponse::decode("{\"sessionId\":\"x\"}").has_value());

    const std::string vector = sync::protocol_test_vector();
    ASTER_CHECK(vector.find("\n") != std::string::npos);
    const auto line = vector.substr(vector.size() - 64);
    ASTER_CHECK(line == base::sha256(vector.substr(0, vector.size() - 65)).hex());
    ASTER_CHECK(sync::session_state_name(sync::SessionState::Active) == "active");
    ASTER_CHECK(sync::transport_kind_name(sync::TransportKind::LanMtls) == "lan-mtls");
}

void test_egress_policy() {
    for (const auto& d : sync::egress_test_vector()) {
        const auto verdict = sync::evaluate_egress(d);
        const bool is_public = d.bytes[0] == 8u || d.bytes[0] == 1u || d.bytes[0] == 203u;
        ASTER_CHECK((verdict == sync::EgressVerdict::Deny) == is_public);
    }
    ASTER_CHECK(sync::is_loopback(sync::make_ipv4("127.0.0.1", 80)));
    ASTER_CHECK(sync::is_link_local(sync::make_ipv4("169.254.1.1", 0)));
    ASTER_CHECK(sync::is_private_lan(sync::make_ipv4("10.0.0.5", 0)));
    ASTER_CHECK(sync::is_private_lan(sync::make_ipv4("172.20.1.1", 0)));
    ASTER_CHECK(!sync::is_private_lan(sync::make_ipv4("172.32.1.1", 0)));
    ASTER_CHECK(sync::is_multicast(sync::make_ipv4("224.0.0.167", 53317)));
    ASTER_CHECK(sync::evaluate_egress(sync::make_ipv4("0.0.0.0", 0)) ==
                sync::EgressVerdict::Deny);
    sync::Destination bt;
    bt.family = sync::AddressFamily::Bluetooth;
    ASTER_CHECK(sync::evaluate_egress(bt) == sync::EgressVerdict::Allow);
    sync::Destination unknown;
    ASTER_CHECK(sync::evaluate_egress(unknown) == sync::EgressVerdict::Deny);
    sync::Destination v6;
    v6.family = sync::AddressFamily::IPv6;
    v6.bytes[0] = 0xfeu;
    v6.bytes[1] = 0x80u;
    ASTER_CHECK(sync::is_link_local(v6));
    ASTER_CHECK(sync::evaluate_egress(v6) == sync::EgressVerdict::Allow);
    ASTER_CHECK(sync::make_ipv4("999.1.1.1", 0).family == sync::AddressFamily::Unknown);
}

void test_transport_contract() {
    sync::LinkCapabilities caps{true, true, false, 1024};
    sync::MockLinkTransport mock{sync::TransportKind::LanMtls, caps};
    ASTER_CHECK(mock.kind() == sync::TransportKind::LanMtls);
    ASTER_CHECK(mock.capabilities().bulk);
    ASTER_CHECK(!mock.capabilities().oob_auth);
    ASTER_CHECK(mock.exchange("early").empty());
    ASTER_CHECK(mock.open("peer"));
    ASTER_CHECK(mock.is_open());
    const std::string msg = "{\"a\":1}";
    ASTER_CHECK(mock.exchange(msg) == msg);
    ASTER_CHECK(mock.exchanges().size() == 1);
    mock.close();
    ASTER_CHECK(!mock.is_open());
    ASTER_CHECK(mock.exchange(msg).empty());
    ASTER_CHECK(!mock.open(""));
}

void test_cas_index() {
    format::OpcPackage pkg;
    base::ByteBuffer small(3, std::byte{0x61});
    ASTER_CHECK(pkg.add_part(make_part("word/document.xml", small)).has_value());
    base::ByteBuffer big(sync::kChunkSize + 7, std::byte{0x78});
    ASTER_CHECK(pkg.add_part(make_part("word/media/x.bin", big)).has_value());

    const auto index = sync::build_package_index(pkg);
    ASTER_CHECK(index.parts.size() == 2);
    ASTER_CHECK(index.total_bytes == small.size() + big.size());
    ASTER_CHECK(index.parts[0].chunks.size() == 1);
    ASTER_CHECK(index.parts[1].chunks.size() == 2);
    ASTER_CHECK(index.parts[1].chunks[0].size == sync::kChunkSize);
    ASTER_CHECK(index.parts[1].chunks[1].size == 7);
    ASTER_CHECK(index.total_chunks == 3);
    ASTER_CHECK(index.parts[0].sha256 == base::sha256(
        reinterpret_cast<const std::uint8_t*>(small.data()), small.size()).hex());

    const auto hashes = sync::all_chunk_hashes(index);
    ASTER_CHECK(hashes.size() == 3);
    ASTER_CHECK(sync::missing_chunk_hashes(index, hashes).empty());
    ASTER_CHECK(sync::missing_chunk_hashes(index, {hashes[0]}).size() == 2);
    // 相同内容块全局去重
    format::OpcPackage dup;
    ASTER_CHECK(dup.add_part(make_part("a.xml", small)).has_value());
    ASTER_CHECK(dup.add_part(make_part("b.xml", small)).has_value());
    const auto dup_index = sync::build_package_index(dup);
    ASTER_CHECK(sync::all_chunk_hashes(dup_index).size() == 1);
}

void test_version_vector() {
    sync::VersionVector a{{"A", 2}, {"B", 1}};
    sync::VersionVector b{{"A", 1}, {"B", 2}};
    sync::VersionVector c{{"A", 2}, {"B", 1}};
    ASTER_CHECK(sync::compare_versions(a, c) == sync::VersionRelation::Equal);
    ASTER_CHECK(sync::compare_versions(a, b) == sync::VersionRelation::Concurrent);
    ASTER_CHECK(sync::compare_versions(sync::VersionVector{{"A", 3}, {"B", 1}}, a) ==
                sync::VersionRelation::Dominates);
    ASTER_CHECK(sync::compare_versions(b, a) == sync::VersionRelation::Concurrent);
    ASTER_CHECK(sync::resolve_sync(a, c, "h1", "h1") == sync::ConflictResolution::FastForward);
    ASTER_CHECK(sync::resolve_sync(a, sync::VersionVector{{"A", 3}, {"B", 1}}, "h1", "h2") ==
                sync::ConflictResolution::AdoptRemote);
    ASTER_CHECK(sync::resolve_sync(a, b, "h1", "h2") == sync::ConflictResolution::PreserveBoth);
    ASTER_CHECK(sync::resolve_sync(a, b, "h1", "h1") == sync::ConflictResolution::FastForward);
    const auto advanced = sync::advance(a, "A");
    ASTER_CHECK(advanced.at("A") == 3);
}

void test_prefs_store() {
    sync::PrefsStore store;
    ASTER_CHECK(store.set("ui.theme", "light", sync::Hlc{100, 0, "A"}, sync::PrefScope::User));
    ASTER_CHECK(store.set("ui.theme", "dark", sync::Hlc{101, 0, "B"}, sync::PrefScope::User));
    const auto theme = store.get("ui.theme");
    ASTER_CHECK(theme.has_value() && theme->value == "dark");
    ASTER_CHECK(!store.set("ui.theme", "old", sync::Hlc{99, 0, "C"}, sync::PrefScope::User));
    ASTER_CHECK(store.get("ui.theme")->value == "dark");

    // HLC 平局用 node_id 裁决
    ASTER_CHECK(sync::compare_hlc(sync::Hlc{100, 0, "A"}, sync::Hlc{100, 0, "B"}) == -1);
    ASTER_CHECK(sync::compare_hlc(sync::Hlc{100, 1, "A"}, sync::Hlc{100, 0, "B"}) == 1);
    ASTER_CHECK(sync::compare_hlc(sync::Hlc{101, 0, "A"}, sync::Hlc{100, 9, "Z"}) == 1);

    // device 作用域永不导出
    ASTER_CHECK(store.set("path.home", "/Users/secret", sync::Hlc{200, 0, "A"},
                          sync::PrefScope::Device));
    ASTER_CHECK(store.size() == 2);
    ASTER_CHECK(store.export_user().size() == 1);
    for (const auto& e : store.export_user()) ASTER_CHECK(e.key != "path.home");
    ASTER_CHECK(!store.merge_remote(sync::PrefEntry{"path.remote", "/tmp",
                                                    sync::Hlc{300, 0, "B"}, false,
                                                    sync::PrefScope::Device}));
    ASTER_CHECK(store.export_user().size() == 1);
    ASTER_CHECK(store.merge_remote(sync::PrefEntry{"ui.language", "zh",
                                                   sync::Hlc{300, 0, "B"}, false,
                                                   sync::PrefScope::User}));
    ASTER_CHECK(store.export_user().size() == 2);
}

} // namespace

void register_sync_tests() {
    ASTER_CASE("sync: SHA-256 known vectors", test_sha256);
    ASTER_CASE("sync: deterministic JSON codec", test_deterministic_json);
    ASTER_CASE("sync: unified protocol DTO", test_protocol_dto);
    ASTER_CASE("sync: scoped egress policy", test_egress_policy);
    ASTER_CASE("sync: ILinkTransport mock", test_transport_contract);
    ASTER_CASE("sync: CAS chunk index", test_cas_index);
    ASTER_CASE("sync: version vectors and conflicts", test_version_vector);
    ASTER_CASE("sync: HLC preference LWW and scope", test_prefs_store);
}
