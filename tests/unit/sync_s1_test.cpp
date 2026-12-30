#include "test_framework.hpp"

#include <aster/base/sha256.hpp>
#include <aster/sync/http_message.hpp>
#include <aster/sync/identity.hpp>
#include <aster/sync/protocol.hpp>
#include <aster/sync/session.hpp>

#include <string>
#include <string_view>
#include <vector>

using namespace aster;

namespace {

void test_trust_store_pairing() {
    sync::TrustStore store;
    ASTER_CHECK(store.create_invitation("room-1", "psk-256bit", "fp-device-B", "135790", 1000));
    ASTER_CHECK(!store.create_invitation("room-1", "psk", "fp", "000000", 1000));
    ASTER_CHECK(store.invitation_count() == 1);
    ASTER_CHECK(store.trusted_count() == 0);

    // 未通过 PIN、未双方确认时不得升级
    ASTER_CHECK(!store.activate("room-1", "keyhash-B", 1001).has_value());
    ASTER_CHECK(store.verify_pin("room-1", "000000", 1001) == sync::PinResult::WrongPin);
    ASTER_CHECK(store.verify_pin("room-1", "000000", 1002) == sync::PinResult::WrongPin);
    ASTER_CHECK(store.verify_pin("room-1", "000000", 1003) == sync::PinResult::WrongPin);
    ASTER_CHECK(store.verify_pin("room-1", "135790", 1004) == sync::PinResult::TooManyAttempts);
    ASTER_CHECK(!store.activate("room-1", "keyhash-B", 1005).has_value());

    sync::TrustStore store2;
    ASTER_CHECK(store2.create_invitation("room-1", "psk", "fp-device-B", "135790", 1000));
    ASTER_CHECK(store2.verify_pin("room-1", "135790", 1001) == sync::PinResult::Ok);
    ASTER_CHECK(store2.confirm_local("room-1", 1002));
    ASTER_CHECK(!store2.activate("room-1", "keyhash-B", 1003).has_value());
    ASTER_CHECK(store2.confirm_remote("room-1", 1004));
    const auto entry = store2.activate("room-1", "keyhash-B", 1005);
    ASTER_CHECK(entry.has_value());
    ASTER_CHECK(entry->fingerprint == "fp-device-B");
    ASTER_CHECK(entry->state == sync::TrustState::Active);
    ASTER_CHECK(entry->sync_scope.size() == 2);
    ASTER_CHECK(store2.is_active("fp-device-B"));
    ASTER_CHECK(store2.trusted_count() == 1);

    // 邀请原子消费，重复激活失败
    ASTER_CHECK(!store2.activate("room-1", "keyhash-attacker", 1006).has_value());
    ASTER_CHECK(store2.verify_pin("room-1", "135790", 1006) == sync::PinResult::Consumed);
    ASTER_CHECK(!store2.confirm_local("room-1", 1006));
}

void test_trust_store_expiry_and_pinning() {
    sync::TrustStore store;
    ASTER_CHECK(store.create_invitation("r", "p", "fp", "111", 0));
    ASTER_CHECK(store.verify_pin("r", "111", sync::kInviteTtlMs) == sync::PinResult::Expired);
    ASTER_CHECK(!store.confirm_local("r", sync::kInviteTtlMs));
    ASTER_CHECK(store.verify_pin("unknown", "111", 1) == sync::PinResult::UnknownInvite);

    sync::TrustStore store2;
    ASTER_CHECK(store2.create_invitation("r", "p", "fp", "111", 0));
    ASTER_CHECK(store2.verify_pin("r", "111", 1) == sync::PinResult::Ok);
    ASTER_CHECK(store2.confirm_local("r", 2));
    ASTER_CHECK(store2.confirm_remote("r", 3));
    ASTER_CHECK(store2.activate("r", "pinned", 4).has_value());
    ASTER_CHECK(store2.verify_key("fp", "pinned") == sync::KeyCheck::Match);
    ASTER_CHECK(store2.verify_key("fp", "changed") == sync::KeyCheck::Mismatch);
    ASTER_CHECK(store2.verify_key("unknown", "x") == sync::KeyCheck::FirstContact);
    ASTER_CHECK(store2.revoke("fp"));
    ASTER_CHECK(store2.verify_key("fp", "pinned") == sync::KeyCheck::Revoked);
    ASTER_CHECK(!store2.is_active("fp"));
    ASTER_CHECK(store2.trusted_count() == 0);
    ASTER_CHECK(sync::trust_state_name(sync::TrustState::Revoked) == "revoked");
    ASTER_CHECK(sync::pin_result_name(sync::PinResult::Expired) == "expired");
}

void test_nonce_lru() {
    sync::TrustStore store;
    ASTER_CHECK(store.consume_nonce("n1"));
    ASTER_CHECK(!store.consume_nonce("n1"));
    ASTER_CHECK(!store.consume_nonce(""));
    for (std::size_t i = 0; i < sync::kNonceCacheSize; ++i) {
        ASTER_CHECK(store.consume_nonce("flood-" + std::to_string(i)));
    }
    // 超出 LRU 容量后最旧的 n1 被淘汰，可再次出现（与 LocalSend 的容量语义一致）
    ASTER_CHECK(store.consume_nonce("n1"));
    ASTER_CHECK(!store.consume_nonce("n1"));
}

void test_http_messages() {
    const std::string raw =
        "POST /api/aster/v1/chunk?sessionId=s-1&hash=aabb&token=t-1 HTTP/1.1\r\n"
        "Host: 192.168.1.20:53317\r\n"
        "Content-Type: application/json\r\n"
        "Content-Length: 7\r\n\r\n"
        "{\"a\":1}";
    const auto req = sync::parse_http_request(raw);
    ASTER_CHECK(req.has_value());
    ASTER_CHECK(req->method == sync::HttpMethod::Post);
    ASTER_CHECK(req->path == "/api/aster/v1/chunk");
    ASTER_CHECK(req->headers.at("host") == "192.168.1.20:53317");
    ASTER_CHECK(req->body == "{\"a\":1}");
    ASTER_CHECK(sync::match_route(*req) == sync::ApiRoute::Chunk);
    ASTER_CHECK(sync::query_param(req->query, "sessionId") == "s-1");
    ASTER_CHECK(sync::query_param(req->query, "token") == "t-1");
    ASTER_CHECK(sync::query_param(req->query, "missing").empty());

    ASTER_CHECK(!sync::parse_http_request("GET / HTTP/1.0\r\n\r\n").has_value());
    ASTER_CHECK(!sync::parse_http_request("no headers").has_value());
    ASTER_CHECK(sync::route_path(sync::ApiRoute::PrepareSync) ==
                "/api/aster/v1/prepare-sync");

    sync::HttpResponse resp;
    resp.status = 409;
    resp.reason = "Conflict";
    resp.body = "{}";
    const std::string wire = resp.serialize();
    ASTER_CHECK(wire.find("HTTP/1.1 409 Conflict\r\n") == 0);
    ASTER_CHECK(wire.find("Content-Length: 2\r\n") != std::string::npos);
    ASTER_CHECK(wire.substr(wire.size() - 2) == "{}");
    const auto err = sync::make_error(422, "Unprocessable Entity", "checksum mismatch");
    ASTER_CHECK(err.serialize().find("HTTP/1.1 422 Unprocessable Entity") == 0);
    ASTER_CHECK(err.body.find("\"error\":\"checksum mismatch\"") != std::string::npos);
}

void test_session_state_machine() {
    sync::SyncSession s;
    ASTER_CHECK(!s.has_active());
    ASTER_CHECK(s.receive_chunk("h", "t", "h") == sync::SessionError::NoActiveSession);
    const std::vector<std::string> hashes{"h1", "h2", "h3"};
    ASTER_CHECK(s.prepare("session-1", hashes) == sync::SessionError::Ok);
    ASTER_CHECK(s.has_active());
    ASTER_CHECK(s.prepare("session-1", hashes) == sync::SessionError::Ok);  // 幂等
    ASTER_CHECK(s.prepare("session-2", hashes) == sync::SessionError::Conflict);
    ASTER_CHECK(sync::session_error_status(sync::SessionError::Conflict) == 409);
    ASTER_CHECK(s.tickets().size() == 3);
    ASTER_CHECK(s.token_for("h1").has_value());
    ASTER_CHECK(!s.token_for("unknown").has_value());
    // 确定性 token，三平台一致
    ASTER_CHECK(s.token_for("h1").value() == sync::chunk_token("session-1", "h1"));
    ASTER_CHECK(s.token_for("h1").value() != s.token_for("h2").value());

    ASTER_CHECK(s.receive_chunk("h1", "wrong", "h1") == sync::SessionError::Unauthorized);
    ASTER_CHECK(s.receive_chunk("h1", *s.token_for("h1"), "bad") ==
                sync::SessionError::ChecksumMismatch);
    ASTER_CHECK(s.receive_chunk("unknown", "t", "unknown") == sync::SessionError::UnknownHash);
    ASTER_CHECK(s.receive_chunk("h1", *s.token_for("h1"), "h1") == sync::SessionError::Ok);
    ASTER_CHECK(s.received_count() == 1);
    ASTER_CHECK(s.missing().size() == 2);
    ASTER_CHECK(s.missing()[0] == "h2");
    // 断线重连：仅请求缺失块
    ASTER_CHECK(s.receive_chunk("h2", *s.token_for("h2"), "h2") == sync::SessionError::Ok);
    ASTER_CHECK(s.missing().size() == 1);
    ASTER_CHECK(s.cancel());
    ASTER_CHECK(!s.has_active());
    ASTER_CHECK(!s.cancel());
    ASTER_CHECK(s.missing().empty());
    ASTER_CHECK(s.prepare("session-3", {"x"}) == sync::SessionError::Ok);
    ASTER_CHECK(s.receive_chunk("x", *s.token_for("x"), "x") == sync::SessionError::Ok);
}

void test_info_dto_and_vector() {
    sync::InfoResponse info;
    info.alias = "Aster Device";
    info.fingerprint = "aabb";
    info.download = true;
    const auto decoded = sync::InfoResponse::decode(info.encode());
    ASTER_CHECK(decoded.has_value());
    ASTER_CHECK(decoded->alias == info.alias && decoded->download);
    ASTER_CHECK(!sync::InfoResponse::decode("{\"version\":\"9.9\"}").has_value());

    const std::string vector = sync::protocol_test_vector();
    const auto nl = vector.size() - 65;
    ASTER_CHECK(vector[nl] == '\n');
    ASTER_CHECK(vector.substr(nl + 1) ==
                base::sha256(vector.substr(0, nl)).hex());
    ASTER_CHECK(vector.find("\"trustPolicy\"") != std::string::npos);
    ASTER_CHECK(vector.find("\"routes\"") != std::string::npos);
    ASTER_CHECK(vector.find("\"chunkToken\"") != std::string::npos);
    ASTER_CHECK(vector.substr(nl + 1) ==
                "990a0ae34b5083f518ad18a324953d655703d749c76a3f084dafbf5aa8cba106");
}

} // namespace

void register_sync_s1_tests() {
    ASTER_CASE("sync S1: TOFU pairing and PIN", test_trust_store_pairing);
    ASTER_CASE("sync S1: expiry, key pinning and revocation", test_trust_store_expiry_and_pinning);
    ASTER_CASE("sync S1: nonce LRU replay protection", test_nonce_lru);
    ASTER_CASE("sync S1: REST message parsing and routing", test_http_messages);
    ASTER_CASE("sync S1: single-session chunk state machine", test_session_state_machine);
    ASTER_CASE("sync S1: info DTO and protocol vector", test_info_dto_and_vector);
}
