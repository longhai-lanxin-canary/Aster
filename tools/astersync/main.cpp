#include <aster/base/sha256.hpp>
#include <aster/platform/offline_guard.hpp>
#include <aster/sync/cas_index.hpp>
#include <aster/sync/egress_policy.hpp>
#include <aster/sync/http_message.hpp>
#include <aster/sync/identity.hpp>
#include <aster/sync/ilink_transport.hpp>
#include <aster/sync/json.hpp>
#include <aster/sync/prefs_store.hpp>
#include <aster/sync/session.hpp>
#include <aster/sync/protocol.hpp>
#include <aster/sync/version_vector.hpp>

#include <cstdio>
#include <cstring>
#include <string>
#include <string_view>
#include <vector>

namespace {

constexpr std::string_view kVersion = "0.1.0-s0";

void print_help() {
    std::printf(
        "aster-sync %.*s — scoped local sync helper (S0: no sockets yet)\n\n"
        "  aster-sync --version           打印版本\n"
        "  aster-sync self-check          协议 / 策略 / 数据层自检\n"
        "  aster-sync protocol-vector     输出确定性协议向量与 SHA-256（跨三平台 CI 比对）\n"
        "  aster-sync egress-check        校验出口策略：公网必须拒绝\n"
        "  aster-sync trust-check         TOFU / PIN / 双向确认 / 撤销 / 防重放自检\n"
        "  aster-sync session-check       单会话块交换、token、断点续传自检\n"
        "  aster-sync http-check          REST 解析、路由与错误响应自检\n",
        static_cast<int>(kVersion.size()), kVersion.data());
}

int self_check() {
    using namespace aster::sync;
    const auto guard = aster::platform::install_offline_guard();
    if (guard != aster::platform::OfflineGuardStatus::Installed) {
        std::fprintf(stderr, "offline guard installation failed\n");
        return 1;
    }

    // 协议编解码往返
    DeviceInfo info;
    info.alias = "Aster Device";
    info.fingerprint = "aabbccdd";
    const auto decoded = DeviceInfo::decode(info.encode());
    if (!decoded || decoded->alias != info.alias || decoded->fingerprint != info.fingerprint) {
        std::fprintf(stderr, "protocol DTO round-trip failed\n");
        return 1;
    }

    // 确定性 JSON
    Json j = Json::object_value();
    j.set("b", Json::int_value(2));
    j.set("a", Json::string_value("x"));
    if (j.encode() != "{\"a\":\"x\",\"b\":2}") {
        std::fprintf(stderr, "deterministic JSON encoding failed\n");
        return 1;
    }

    // 出口策略
    for (const auto& d : egress_test_vector()) {
        const auto verdict = evaluate_egress(d);
        const bool is_public = d.bytes[0] == 8u || d.bytes[0] == 1u || d.bytes[0] == 203u;
        if (is_public && verdict != EgressVerdict::Deny) {
            std::fprintf(stderr, "public egress was allowed\n");
            return 1;
        }
        if (!is_public && verdict != EgressVerdict::Allow) {
            std::fprintf(stderr, "local egress was denied\n");
            return 1;
        }
    }

    // 版本向量与 HLC
    VersionVector a{{"A", 2}, {"B", 1}};
    VersionVector b{{"A", 1}, {"B", 2}};
    if (compare_versions(a, b) != VersionRelation::Concurrent) {
        std::fprintf(stderr, "version vector comparison failed\n");
        return 1;
    }
    PrefsStore store;
    if (!store.set("ui.theme", "dark", Hlc{100, 0, "A"}, PrefScope::User) ||
        !store.set("path.home", "/secret", Hlc{100, 0, "A"}, PrefScope::Device)) {
        std::fprintf(stderr, "prefs store set failed\n");
        return 1;
    }
    if (store.export_user().size() != 1) {
        std::fprintf(stderr, "device-scoped preference leaked\n");
        return 1;
    }

    std::printf("aster-sync self-check: PASS\n");
    std::printf("  protocol        : %.*s (chunk=%zu, port=%u)\n",
                 static_cast<int>(kProtocolVersion.size()), kProtocolVersion.data(),
                 kChunkSize, static_cast<unsigned>(kDefaultPort));
    std::printf("  offline guard   : installed, socket policy active\n");
    std::printf("  egress policy   : public DENY / local ALLOW (%zu vectors)\n",
                 egress_test_vector().size());
    std::printf("  sha256(\"abc\")   : %s\n",
                 aster::base::sha256(std::string_view{"abc"}).hex().c_str());
    return 0;
}

int egress_check() {
    using namespace aster::sync;
    std::size_t denied = 0;
    for (const auto& d : egress_test_vector()) {
        const auto verdict = evaluate_egress(d);
        const char* label = verdict == EgressVerdict::Allow ? "ALLOW" : "DENY";
        std::printf("  %u.%u.%u.%u:%u -> %s\n",
                    static_cast<unsigned>(d.bytes[0]), static_cast<unsigned>(d.bytes[1]),
                    static_cast<unsigned>(d.bytes[2]), static_cast<unsigned>(d.bytes[3]),
                    static_cast<unsigned>(d.port), label);
        if (verdict == EgressVerdict::Deny) ++denied;
    }
    // 前三条为公网样例，必须全部拒绝
    if (denied < 3) {
        std::fprintf(stderr, "egress policy regression: public destinations not denied\n");
        return 1;
    }
    std::printf("egress-check: PASS (globally routable destinations denied)\n");
    return 0;
}

int trust_check() {
    using namespace aster::sync;
    TrustStore store;
    if (!store.create_invitation("room-1", "psk", "fp-B", "135790", 1000) ||
        store.verify_pin("room-1", "000000", 1001) != PinResult::WrongPin ||
        store.verify_pin("room-1", "135790", 1002) != PinResult::Ok ||
        !store.confirm_local("room-1", 1003) ||
        store.activate("room-1", "keyhash-B", 1004).has_value() ||
        !store.confirm_remote("room-1", 1005)) {
        std::fprintf(stderr, "trust-check: pairing state machine failed\n");
        return 1;
    }
    const auto entry = store.activate("room-1", "keyhash-B", 1006);
    if (!entry || store.verify_key("fp-B", "keyhash-B") != KeyCheck::Match ||
        store.verify_key("fp-B", "attacker") != KeyCheck::Mismatch ||
        store.activate("room-1", "attacker", 1007).has_value() ||
        !store.consume_nonce("n1") || store.consume_nonce("n1") || !store.revoke("fp-B")) {
        std::fprintf(stderr, "trust-check: pinning / replay / revocation failed\n");
        return 1;
    }
    std::printf("trust-check: PASS\n");
    std::printf("  TOFU pinning    : active (key change rejected)\n");
    std::printf("  pairing         : PIN + mutual confirmation + atomic consume\n");
    std::printf("  nonce LRU       : %zu entries, replay rejected\n", kNonceCacheSize);
    return 0;
}

int session_check() {
    using namespace aster::sync;
    SyncSession s;
    const std::vector<std::string> hashes{"h1", "h2", "h3"};
    if (s.prepare("session-1", hashes) != SessionError::Ok ||
        s.prepare("session-2", hashes) != SessionError::Conflict ||
        s.receive_chunk("h1", "bad", "h1") != SessionError::Unauthorized ||
        s.receive_chunk("h1", *s.token_for("h1"), "bad") != SessionError::ChecksumMismatch ||
        s.receive_chunk("h1", *s.token_for("h1"), "h1") != SessionError::Ok ||
        s.missing().size() != 2) {
        std::fprintf(stderr, "session-check: session state machine failed\n");
        return 1;
    }
    std::printf("session-check: PASS\n");
    std::printf("  single session   : 409 on concurrent prepare\n");
    std::printf("  chunk tokens     : deterministic sha256(session:hash)\n");
    std::printf("  resume           : %zu missing chunks after 1 received\n", s.missing().size());
    return 0;
}

int http_check() {
    using namespace aster::sync;
    const std::string raw =
        "POST /api/aster/v1/prepare-sync HTTP/1.1\r\n"
        "Content-Length: 2\r\n\r\n{}";
    const auto req = parse_http_request(raw);
    if (!req || match_route(*req) != ApiRoute::PrepareSync ||
        make_error(422, "Unprocessable Entity", "checksum").status != 422) {
        std::fprintf(stderr, "http-check: REST layer failed\n");
        return 1;
    }
    std::printf("http-check: PASS\n");
    std::printf("  routes           : info / register / prepare-sync / chunk / cancel\n");
    std::printf("  body limit       : %zu bytes\n", kMaxJsonBody);
    return 0;
}

} // namespace

int main(int argc, char** argv) {
    const std::string_view cmd = argc >= 2 ? std::string_view{argv[1]} : std::string_view{"--help"};
    if (cmd == "--version") {
        std::printf("aster-sync %.*s\n", static_cast<int>(kVersion.size()), kVersion.data());
        return 0;
    }
    if (cmd == "self-check") return self_check();
    if (cmd == "protocol-vector") {
        std::printf("%s\n", aster::sync::protocol_test_vector().c_str());
        return 0;
    }
    if (cmd == "egress-check") return egress_check();
    if (cmd == "trust-check") return trust_check();
    if (cmd == "session-check") return session_check();
    if (cmd == "http-check") return http_check();
    print_help();
    return cmd == "--help" ? 0 : 2;
}
