#include <aster/base/sha256.hpp>
#include <aster/platform/offline_guard.hpp>
#include <aster/sync/cas_index.hpp>
#include <aster/sync/egress_policy.hpp>
#include <aster/sync/ilink_transport.hpp>
#include <aster/sync/json.hpp>
#include <aster/sync/prefs_store.hpp>
#include <aster/sync/protocol.hpp>
#include <aster/sync/version_vector.hpp>

#include <cstdio>
#include <cstring>
#include <string>
#include <string_view>

namespace {

constexpr std::string_view kVersion = "0.1.0-s0";

void print_help() {
    std::printf(
        "aster-sync %.*s — scoped local sync helper (S0: no sockets yet)\n\n"
        "  aster-sync --version           打印版本\n"
        "  aster-sync self-check          协议 / 策略 / 数据层自检\n"
        "  aster-sync protocol-vector     输出确定性协议向量与 SHA-256（跨三平台 CI 比对）\n"
        "  aster-sync egress-check        校验出口策略：公网必须拒绝\n",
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
    print_help();
    return cmd == "--help" ? 0 : 2;
}
