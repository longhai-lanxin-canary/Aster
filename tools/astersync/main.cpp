#include <aster/base/sha256.hpp>
#include <aster/platform/offline_guard.hpp>
#include <aster/base/types.hpp>
#include <aster/format/opc_package.hpp>
#include <aster/sync/bundle.hpp>
#include <aster/sync/cas_index.hpp>
#include <aster/sync/egress_policy.hpp>
#include <aster/sync/http_message.hpp>
#include <aster/sync/identity.hpp>
#include <aster/sync/ilink_transport.hpp>
#include <aster/sync/library_sync.hpp>
#include <aster/sync/multicast.hpp>
#include <aster/sync/json.hpp>
#include <aster/sync/prefs_db.hpp>
#include <aster/sync/prefs_store.hpp>
#include <aster/sync/prefs_sync.hpp>
#include <aster/sync/session.hpp>
#include <aster/sync/protocol.hpp>
#include <aster/sync/oob_pairing.hpp>
#include <aster/sync/tls_policy.hpp>
#include <aster/sync/trust_db.hpp>
#include <aster/sync/version_vector.hpp>

#include "lan_interface.hpp"
#include "lan_link.hpp"
#include "lan_server.hpp"
#include "lan_socket.hpp"
#include "bluetooth_oob.hpp"
#include "platform_tls.hpp"

#include <algorithm>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <thread>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <optional>
#include <random>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

constexpr std::string_view kVersion = "0.1.0-s4.4";

bool read_file(const char* path, aster::base::ByteBuffer& out) {
    std::ifstream in{path, std::ios::binary};
    if (!in) return false;
    std::string text{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
    out.assign(reinterpret_cast<const aster::base::Byte*>(text.data()),
               reinterpret_cast<const aster::base::Byte*>(text.data()) + text.size());
    return true;
}

bool write_file(const char* path, const aster::base::ByteBuffer& bytes) {
    std::ofstream out{path, std::ios::binary | std::ios::trunc};
    if (!out) return false;
    out.write(reinterpret_cast<const char*>(bytes.data()),
              static_cast<std::streamsize>(bytes.size()));
    return out.good();
}

void print_help() {
    std::printf(
        "aster-sync %.*s — scoped local sync helper (S3/S4 LAN bearer + ADR-017 mTLS)\n\n"
        "  aster-sync --version           打印版本\n"
        "  aster-sync self-check          协议 / 策略 / 数据层自检\n"
        "  aster-sync protocol-vector     输出确定性协议向量与 SHA-256（跨三平台 CI 比对）\n"
        "  aster-sync egress-check        校验出口策略：公网必须拒绝\n"
        "  aster-sync trust-check         TOFU / PIN / 双向确认 / 撤销 / 防重放自检\n"
        "  aster-sync trust-init <trust.db> <alias> [device-id] [keystore-dir]\n"
        "                                     创建本机身份并落盘；提供 keystore-dir 时绑定真实 TLS 身份\n"
        "  aster-sync trust-show <trust.db>  打印身份、已钉扎设备与未完成邀请\n"
        "  aster-sync trust-invite <trust.db> <room-id> <peer-fingerprint> <pin> [now-ms]\n"
        "                                     创建一次性邀请（仅保存 PIN / PSK 哈希）\n"
        "  aster-sync trust-pin <trust.db> <room-id> <pin> [now-ms]\n"
        "                                     校验 PIN 并持久化尝试次数\n"
        "  aster-sync trust-confirm <trust.db> <room-id> local|remote [now-ms]\n"
        "                                     记录本地 / 远端确认\n"
        "  aster-sync trust-activate <trust.db> <room-id> <pinned-key-hash> [now-ms]\n"
        "                                     升级邀请为 Active 信任条目\n"
        "  aster-sync trust-revoke <trust.db> <fingerprint>\n"
        "                                     撤销已配对设备\n"
        "  aster-sync session-check       单会话块交换、token、断点续传自检\n"
        "  aster-sync http-check          REST 解析、路由与错误响应自检\n"
        "  aster-sync lan-check           LAN 承载门禁：公网目标拒绝、响应解析、无 DNS\n"
        "  aster-sync lan-interfaces      列出本机 IPv4 接口与白名单分类（VPN / 容器网桥被拒绝）\n"
        "  aster-sync lan-discover <ip[:port]>...\n"
        "  aster-sync lan-discover --scan <cidr> <port> [--timeout-ms N]\n"
        "                                     发现 LAN 设备（GET /info；扫描仅限白名单接口的子网）\n"
        "  aster-sync lan-register <ip[:port]> <alias> [fingerprint]\n"
        "                                     向接收端 POST /register 通告自身发现元数据\n"
        "  aster-sync lan-guide           三端统一的无路由热点引导（同一段文案）\n"
        "  aster-sync lan-announce <local-ip> <alias> [fingerprint] [count]\n"
        "                                     有界发送 UDP 组播公告到 224.0.0.167:53317（TTL=1）\n"
        "  aster-sync lan-listen <local-ip> [timeout-ms]\n"
        "                                     用户显式发起的有界组播发现窗口（无后台监听）\n"
        "  aster-sync lan-serve <bind-ip> <port> <out-dir> [max-requests]\n"
        "                                     用户显式启动的有界接收端（默认仅本地地址）\n"
        "  aster-sync lan-send <ip:port> <bundle.asterpack> [out-dir] [break-after]\n"
        "                                     经真实链路执行 info → prepare → chunk → cancel；\n"
        "                                     清单作为 CAS 块传输，break-after 模拟断连以验证续传\n"
        "  aster-sync tls-contract        打印 ADR-017 mTLS 契约向量（JSON + SHA-256，跨平台一致）\n"
        "  aster-sync tls-identity <keystore-dir> <device-id> [alias]\n"
        "                                     加载或创建原生 keystore 中的 ECDSA P-256 身份\n"
        "  aster-sync lan-serve-tls <keystore-dir> <device-id> <alias> <bind-ip> <port> <out-dir>\n"
        "                         [max-requests] [peer-pin|tofu] [trust.db] [prefs.db]\n"
        "                         [library-root] [doc-name]\n"
        "                                     TLS 1.3 双向认证接收端（公钥固定，无明文回退；\n"
        "                                     trust.db 持久化 TOFU pin 并执行撤销检查；\n"
        "                                     prefs.db / library-root 挂载偏好与冲突安全入库）\n"
        "  aster-sync lan-send-tls <keystore-dir> <device-id> <alias> <ip:port> <bundle.asterpack>\n"
        "                         <out-dir> [break-after] [peer-pin|tofu] [trust.db]\n"
        "                                     经 mTLS 执行完整同步；提供 trust.db 时持久化 TOFU pin\n"
        "  aster-sync oob-contract        打印 ADR-014 蓝牙 OOB 6 位比对契约向量（JSON + SHA-256）\n"
        "  aster-sync bt-oob-info         打印当前平台蓝牙 RFCOMM 后端与默认 channel\n"
        "  aster-sync oob-check <keystore-dir> <trust.db>\n"
        "                                     无硬件内存回路自检：真实 TLS 身份 → 6 位数字比对\n"
        "                                     → 双向信任落盘 → 篡改数字码拒绝\n"
        "  aster-sync bt-oob-serve <bdaddr|any> <channel> <keystore-dir> <device-id> <alias>\n"
        "                         <trust.db> <timeout-ms> <confirm-code>\n"
        "  aster-sync bt-oob-connect <bdaddr> <channel> <keystore-dir> <device-id> <alias>\n"
        "                           <trust.db> <timeout-ms> <confirm-code>\n"
        "                                     Bluetooth Classic RFCOMM OOB 引导（仅交换证书\n"
        "                                     SPKI 与 6 位比对码；不传文档 bulk 数据）\n"
        "  aster-sync lan-repack <out-dir> <out.asterpack>\n"
        "                                     接收端由清单 + CAS 块重组并校验 .asterpack\n"
        "  aster-sync bundle-create <file.docx> <out.asterpack> [device-id] [dev:count[,dev2:count]]\n"
        "                                     生成传输无关的 CAS 同步载荷（默认 local / local:1）\n"
        "  aster-sync bundle-inspect <file.asterpack>\n"
        "                                     校验每个 CAS 块并报告载荷清单\n"
        "  aster-sync bundle-apply <file.asterpack> <out.docx>\n"
        "                                     重组装 OPC 包并还原逐字节一致的 docx\n"
        "  aster-sync bundle-diff <base.asterpack> <new.asterpack>\n"
        "                                     报告新载荷相对本地已有 CAS 块的差量\n"
        "  aster-sync library-apply <root> <name.docx> <bundle.asterpack> [now-ms]\n"
        "                                     把载荷应用进接收端同步库（冲突副本 / 墓碑 / 原子入库）\n"
        "  aster-sync library-state <root>\n"
        "                                     打印同步库状态（版本向量、墓碑、来源设备）\n"
        "  aster-sync library-delete <root> <name.docx> [now-ms]\n"
        "                                     本地删除：推进版本向量并落墓碑\n"
        "  aster-sync prefs-set <prefs.db> <device> <key> <value> [wall-ms] [user|device]\n"
        "  aster-sync prefs-remove <prefs.db> <device> <key> [wall-ms]\n"
        "                                     写入 / 删除一条偏好（device 作用域永不外传）\n"
        "  aster-sync prefs-show <prefs.db>  打印全部偏好与快照数量\n"
        "  aster-sync prefs-export <prefs.db> <out.json>\n"
        "                                     导出用户作用域互换包（不含 device 作用域）\n"
        "  aster-sync prefs-import <prefs.db> <in.json> [now-ms]\n"
        "                                     校验并合并远端偏好，报告变更条数\n"
        "  aster-sync prefs-rollback <prefs.db> <at-ms> [now-ms]\n"
        "                                     回滚到 at-ms 之前最近的快照（30 天窗口）\n"
        "  aster-sync prefs-sync-tls <keystore> <device-id> <alias> <ip:port> <prefs.db>\n"
        "                                     [peer-pin|tofu] [trust.db]\n"
        "                                     通过 mTLS 双向合并用户偏好（device 作用域永不外传）\n",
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
    HttpRequest prefs_req;
    prefs_req.method = HttpMethod::Post;
    prefs_req.path = std::string{kRoutePrefsSync};
    if (!req || match_route(*req) != ApiRoute::PrepareSync ||
        match_route(prefs_req) != ApiRoute::PrefsSync ||
        make_error(422, "Unprocessable Entity", "checksum").status != 422) {
        std::fprintf(stderr, "http-check: REST layer failed\n");
        return 1;
    }
    std::printf("http-check: PASS\n");
    std::printf("  routes           : info / register / prepare-sync / chunk / cancel / prefs-sync\n");
    std::printf("  body limit       : %zu bytes\n", kMaxJsonBody);
    return 0;
}

std::optional<aster::sync::VersionVector> parse_version_vector(std::string_view text) {
    aster::sync::VersionVector v;
    std::size_t pos = 0;
    while (pos <= text.size()) {
        const std::size_t comma = text.find(',', pos);
        const std::string_view part = text.substr(
            pos, comma == std::string_view::npos ? std::string_view::npos : comma - pos);
        const std::size_t colon = part.find(':');
        if (colon == std::string_view::npos || colon == 0 || colon + 1 == part.size()) {
            return std::nullopt;
        }
        std::uint64_t counter = 0;
        for (const char c : part.substr(colon + 1)) {
            if (c < '0' || c > '9') return std::nullopt;
            counter = counter * 10u + static_cast<std::uint64_t>(c - '0');
            if (counter > 1000000000ULL) return std::nullopt;
        }
        if (counter == 0 || !v.emplace(std::string{part.substr(0, colon)}, counter).second) {
            return std::nullopt;
        }
        if (comma == std::string_view::npos) break;
        pos = comma + 1;
        if (pos == text.size()) return std::nullopt;
    }
    return v;
}

int bundle_create(const char* src, const char* dst,
                  const char* device_id = "local",
                  std::string_view version_text = "local:1") {
    using aster::base::ByteBuffer;
    using aster::base::ByteView;
    const auto version = parse_version_vector(version_text);
    if (!version || device_id == nullptr || device_id[0] == '\0') {
        std::fprintf(stderr, "bundle-create: invalid device id or version vector (expected dev:1[,dev2:2])\n");
        return 2;
    }
    ByteBuffer doc;
    if (!read_file(src, doc)) {
        std::fprintf(stderr, "cannot read %s\n", src);
        return 1;
    }
    auto pkg = aster::format::default_opc_container().unpack(ByteView{doc.data(), doc.size()});
    if (!pkg) {
        std::fprintf(stderr, "unpack failed: %s\n", pkg.error().message.c_str());
        return 1;
    }
    const auto bundle = aster::sync::create_bundle(
        pkg.value(), *version, device_id);
    if (!bundle) {
        std::fprintf(stderr, "bundle creation failed: %s\n", bundle.error().message.c_str());
        return 1;
    }
    if (!write_file(dst, bundle.value())) {
        std::fprintf(stderr, "cannot write %s\n", dst);
        return 1;
    }
    const auto view = aster::sync::read_bundle(
        ByteView{bundle.value().data(), bundle.value().size()});
    if (!view) {
        std::fprintf(stderr, "bundle self-validation failed: %s\n", view.error().message.c_str());
        return 1;
    }
    std::printf("bundle-create: PASS (%s)\n", dst);
    std::printf("  source parts    : %zu\n", view.value().manifest.parts.size());
    std::printf("  CAS chunks      : %zu\n", view.value().chunks.size());
    std::printf("  payload         : %zu bytes (docx %zu -> bundle %zu)\n",
                view.value().total_bytes, doc.size(), bundle.value().size());
    return 0;
}

int bundle_inspect(const char* path) {
    using aster::base::ByteBuffer;
    using aster::base::ByteView;
    ByteBuffer raw;
    if (!read_file(path, raw)) {
        std::fprintf(stderr, "cannot read %s\n", path);
        return 1;
    }
    const auto view = aster::sync::read_bundle(ByteView{raw.data(), raw.size()});
    if (!view) {
        std::fprintf(stderr, "bundle validation failed: %s\n", view.error().message.c_str());
        return 1;
    }
    const auto& v = view.value();
    std::printf("bundle-inspect: PASS (%s)\n", path);
    std::printf("  protocol        : %s\n", v.manifest.protocol_version.c_str());
    std::printf("  device          : %s\n", v.manifest.device_id.c_str());
    std::printf("  parts           : %zu\n", v.manifest.parts.size());
    std::printf("  verified chunks : %zu (%zu bytes)\n", v.chunks.size(), v.total_bytes);
    for (const auto& p : v.manifest.parts) {
        std::printf("    %-40s %8zu bytes  %zu chunks\n", p.name.c_str(), p.size,
                    p.chunk_hashes.size());
    }
    return 0;
}

int bundle_apply(const char* src, const char* dst) {
    using aster::base::ByteBuffer;
    using aster::base::ByteView;
    ByteBuffer raw;
    if (!read_file(src, raw)) {
        std::fprintf(stderr, "cannot read %s\n", src);
        return 1;
    }
    const auto view = aster::sync::read_bundle(ByteView{raw.data(), raw.size()});
    if (!view) {
        std::fprintf(stderr, "bundle validation failed: %s\n", view.error().message.c_str());
        return 1;
    }
    auto pkg = aster::sync::apply_bundle(view.value());
    if (!pkg) {
        std::fprintf(stderr, "reassemble failed: %s\n", pkg.error().message.c_str());
        return 1;
    }
    const auto docx = aster::format::default_opc_container().pack(pkg.value());
    if (!docx) {
        std::fprintf(stderr, "pack failed: %s\n", docx.error().message.c_str());
        return 1;
    }
    if (!write_file(dst, docx.value())) {
        std::fprintf(stderr, "cannot write %s\n", dst);
        return 1;
    }
    std::printf("bundle-apply: PASS (%s)\n", dst);
    std::printf("  reassembled     : %zu parts, %zu bytes\n",
                pkg.value().part_count(), docx.value().size());
    std::printf("  every chunk and every part SHA-256 verified\n");
    return 0;
}

int bundle_diff(const char* base_path, const char* new_path) {
    using aster::base::ByteBuffer;
    using aster::base::ByteView;
    ByteBuffer base_raw, new_raw;
    if (!read_file(base_path, base_raw) || !read_file(new_path, new_raw)) {
        std::fprintf(stderr, "cannot read bundle files\n");
        return 1;
    }
    const auto base = aster::sync::read_bundle(ByteView{base_raw.data(), base_raw.size()});
    const auto next = aster::sync::read_bundle(ByteView{new_raw.data(), new_raw.size()});
    if (!base || !next) {
        std::fprintf(stderr, "bundle validation failed\n");
        return 1;
    }
    std::vector<std::string> available;
    for (const auto& [hash, bytes] : base.value().chunks) {
        (void)bytes;
        available.push_back(hash);
    }
    const auto missing = aster::sync::missing_bundle_chunks(next.value(), available);
    std::printf("bundle-diff: PASS\n");
    std::printf("  base chunks      : %zu\n", available.size());
    std::printf("  new chunks       : %zu\n", next.value().chunks.size());
    std::printf("  chunks to fetch  : %zu\n", missing.size());
    std::size_t bytes = 0;
    for (const auto& hash : missing) {
        const auto it = next.value().chunks.find(hash);
        if (it != next.value().chunks.end()) bytes += it->second.size();
    }
    std::printf("  delta bytes      : %zu (of %zu)\n", bytes, next.value().total_bytes);
    return 0;
}

int library_apply(const char* root, const char* name, const char* bundle_path,
                  std::int64_t now_ms) {
    using aster::base::ByteBuffer;
    using aster::base::ByteView;
    ByteBuffer raw;
    if (!read_file(bundle_path, raw)) {
        std::fprintf(stderr, "cannot read %s\n", bundle_path);
        return 1;
    }
    const auto view = aster::sync::read_bundle(ByteView{raw.data(), raw.size()});
    if (!view) {
        std::fprintf(stderr, "bundle validation failed: %s\n", view.error().message.c_str());
        return 1;
    }
    aster::sync::SyncLibrary library{root};
    auto loaded = library.load();
    if (!loaded) {
        std::fprintf(stderr, "library load failed: %s\n", loaded.error().message.c_str());
        return 1;
    }
    auto outcome = library.apply_bundle(view.value(), name, now_ms);
    if (!outcome) {
        std::fprintf(stderr, "library apply failed: %s\n", outcome.error().message.c_str());
        return 1;
    }
    const char* action = "no-change";
    switch (outcome.value().action) {
        case aster::sync::LibraryAction::AdoptRemote: action = "adopt-remote"; break;
        case aster::sync::LibraryAction::KeepLocal: action = "keep-local"; break;
        case aster::sync::LibraryAction::ConflictCopy: action = "conflict-copy"; break;
        case aster::sync::LibraryAction::NoChange: action = "no-change"; break;
    }
    std::printf("library-apply: PASS (%s)\n", action);
    std::printf("  file            : %s\n", outcome.value().file_name.c_str());
    std::printf("  sha256          : %s\n", outcome.value().sha256.c_str());
    if (!outcome.value().conflict_name.empty()) {
        std::printf("  conflict copy   : %s\n", outcome.value().conflict_name.c_str());
    }
    if (outcome.value().action != aster::sync::LibraryAction::KeepLocal) {
        std::printf("  receiver gate   : Dropped=0, whole-package coverage complete\n");
    } else {
        std::printf("  receiver gate   : skipped (local version is newer)\n");
    }
    return 0;
}

int library_state(const char* root) {
    aster::sync::SyncLibrary library{root};
    auto loaded = library.load();
    if (!loaded) {
        std::fprintf(stderr, "library load failed: %s\n", loaded.error().message.c_str());
        return 1;
    }
    std::printf("library-state (%s)\n", root);
    std::printf("  entries         : %zu\n", library.entries().size());
    for (const auto& [name, e] : library.entries()) {
        std::printf("  %-44s %s sha=%s origin=%s vv=", name.c_str(),
                    e.deleted ? "deleted" : "present", e.sha256.substr(0, 12).c_str(),
                    e.origin_device.c_str());
        bool first = true;
        for (const auto& [device, counter] : e.version) {
            std::printf("%s%s:%llu", first ? "" : ",", device.c_str(),
                        static_cast<unsigned long long>(counter));
            first = false;
        }
        if (e.deleted) {
            std::printf(" deletedAt=%lld", static_cast<long long>(e.deleted_at_ms));
        }
        std::printf("\n");
    }
    return 0;
}

int library_delete(const char* root, const char* name, std::int64_t now_ms) {
    aster::sync::SyncLibrary library{root};
    auto loaded = library.load();
    if (!loaded) {
        std::fprintf(stderr, "library load failed: %s\n", loaded.error().message.c_str());
        return 1;
    }
    auto done = library.record_local_delete(name, "local", now_ms);
    if (!done) {
        std::fprintf(stderr, "library delete failed: %s\n", done.error().message.c_str());
        return 1;
    }
    std::printf("library-delete: PASS (tombstone recorded for %s)\n", name);
    return 0;
}

std::int64_t parse_now_or_clock(int argc, char** argv, int index) {
    if (argc > index) return std::strtoll(argv[index], nullptr, 10);
    return std::chrono::duration_cast<std::chrono::milliseconds>(
               std::chrono::system_clock::now().time_since_epoch())
        .count();
}

int prefs_set(const char* db_path, const char* device, const char* key, const char* value,
              std::int64_t wall_ms, bool remove,
              aster::sync::PrefScope scope = aster::sync::PrefScope::User) {
    aster::sync::PrefsDatabase db{db_path, device};
    auto loaded = db.load();
    if (!loaded) {
        std::fprintf(stderr, "prefs load failed: %s\n", loaded.error().message.c_str());
        return 1;
    }
    const aster::sync::Hlc clock{static_cast<std::uint64_t>(wall_ms), 0, device};
    auto changed = remove ? db.remove(key, clock)
                          : db.set(key, value, clock, scope);
    if (!changed) {
        std::fprintf(stderr, "%s failed: %s\n", remove ? "prefs-remove" : "prefs-set",
                     changed.error().message.c_str());
        return 1;
    }
    if (!changed.value()) {
        std::printf("%s: SKIPPED (a newer HLC already wins)\n",
                    remove ? "prefs-remove" : "prefs-set");
        return 0;
    }
    std::printf("%s: PASS (%s, scope=%s, device=%s, wallMs=%lld, snapshots=%zu)\n",
                remove ? "prefs-remove" : "prefs-set", key,
                remove ? "user" : (scope == aster::sync::PrefScope::Device ? "device" : "user"),
                device, static_cast<long long>(wall_ms), db.snapshot_count());
    return 0;
}

int prefs_show(const char* db_path) {
    aster::sync::PrefsDatabase db{db_path, ""};
    auto loaded = db.load();
    if (!loaded) {
        std::fprintf(stderr, "prefs load failed: %s\n", loaded.error().message.c_str());
        return 1;
    }
    std::printf("prefs-show (%s)\n", db_path);
    std::printf("  entries         : %zu\n", db.store().size());
    std::printf("  snapshots       : %zu\n", db.snapshot_count());
    for (const auto& [key, entry] : db.store().entries()) {
        std::printf("  %-24s %-8s %s%s  hlc=%llu/%u/%s\n", key.c_str(),
                    entry.scope == aster::sync::PrefScope::Device ? "device" : "user",
                    entry.tombstone ? "(tombstone)" : entry.value.c_str(),
                    entry.tombstone ? "" : "",
                    static_cast<unsigned long long>(entry.clock.wall_ms), entry.clock.counter,
                    entry.clock.node_id.c_str());
    }
    return 0;
}

int prefs_export(const char* db_path, const char* out_path) {
    aster::sync::PrefsDatabase db{db_path, ""};
    auto loaded = db.load();
    if (!loaded) {
        std::fprintf(stderr, "prefs load failed: %s\n", loaded.error().message.c_str());
        return 1;
    }
    const std::string bundle = db.export_user_bundle();
    std::ofstream out{out_path, std::ios::binary | std::ios::trunc};
    out.write(bundle.data(), static_cast<std::streamsize>(bundle.size()));
    if (!out.good()) {
        std::fprintf(stderr, "cannot write %s\n", out_path);
        return 1;
    }
    std::printf("prefs-export: PASS (%s, %zu bytes, user-scope only)\n", out_path, bundle.size());
    return 0;
}

int prefs_import(const char* db_path, const char* in_path, std::int64_t now_ms) {
    aster::base::ByteBuffer raw;
    if (!read_file(in_path, raw)) {
        std::fprintf(stderr, "cannot read %s\n", in_path);
        return 1;
    }
    aster::sync::PrefsDatabase db{db_path, ""};
    auto loaded = db.load();
    if (!loaded) {
        std::fprintf(stderr, "prefs load failed: %s\n", loaded.error().message.c_str());
        return 1;
    }
    const std::string_view text{reinterpret_cast<const char*>(raw.data()), raw.size()};
    auto applied = db.import_user_bundle(text, now_ms);
    if (!applied) {
        std::fprintf(stderr, "prefs-import failed: %s\n", applied.error().message.c_str());
        return 1;
    }
    std::printf("prefs-import: PASS (applied %zu field(s), snapshots=%zu)\n", applied.value(),
                db.snapshot_count());
    return 0;
}

int prefs_rollback(const char* db_path, std::int64_t at_ms, std::int64_t now_ms) {
    aster::sync::PrefsDatabase db{db_path, "local"};
    auto loaded = db.load();
    if (!loaded) {
        std::fprintf(stderr, "prefs load failed: %s\n", loaded.error().message.c_str());
        return 1;
    }
    auto restored = db.rollback(at_ms, now_ms);
    if (!restored) {
        std::fprintf(stderr, "prefs-rollback failed: %s\n", restored.error().message.c_str());
        return 1;
    }
    std::printf("prefs-rollback: PASS (restored %zu user field(s) with fresh clocks)\n",
                restored.value());
    return 0;
}

std::string make_request(std::string_view method, std::string_view target,
                         std::string_view body, std::string_view content_type) {
    std::string out = std::string{method} + " " + std::string{target} + " HTTP/1.1\r\n";
    out += "Host: localhost\r\n";
    out += "Content-Type: " + std::string{content_type} + "\r\n";
    out += "Content-Length: " + std::to_string(body.size()) + "\r\n";
    out += "Connection: close\r\n\r\n";
    out.append(body);
    return out;
}

/// ADR-017 客户端会话参数：非空时走平台原生 mTLS 后端，空表示 S3 明文骨架。
struct TlsClient {
    aster::sync::platform::ITlsBackend* backend{nullptr};
    aster::sync::TrustDatabase* trust_db{nullptr};
    aster::sync::TlsPeerPolicy policy;
    aster::sync::platform::TlsIdentity last_peer;
    aster::sync::TlsVerdict verdict{aster::sync::TlsVerdict::HandshakeFailed};

    void refresh_policy() {
        if (trust_db != nullptr) {
            policy.trusted_pins = trust_db->trusted_pins();
            policy.revoked_pins = trust_db->revoked_pins();
            policy.allow_first_contact = true;
        }
    }
};

/// 一次 REST 往返 = 一次本地链路连接；目标在 connect() 之前经出口策略判定。
std::optional<aster::sync::HttpResponse> lan_exchange(std::string_view target,
                                                       std::string_view request,
                                                       std::string* error,
                                                       TlsClient* tls = nullptr) {
    using namespace aster::sync;
    std::string raw;
    if (tls == nullptr) {
        lan::LanLinkTransport link;
        if (!link.open(target)) {
            *error = "open: " + link.last_error();
            return std::nullopt;
        }
        raw = link.exchange(request);
        if (raw.empty()) {
            *error = "exchange: " + link.last_error();
            return std::nullopt;
        }
    } else {
        if (tls->backend == nullptr) {
            *error = "TLS backend unavailable";
            return std::nullopt;
        }
        std::string ip;
        std::uint16_t port = kDefaultPort;
        if (!lan::split_target(target, &ip, &port)) {
            *error = "invalid target (expected ipv4:port)";
            return std::nullopt;
        }
        const Destination dest = make_ipv4(ip, port);
        if (dest.family != AddressFamily::IPv4) {
            *error = "invalid IPv4 literal (no DNS / hostnames allowed)";
            return std::nullopt;
        }
        lan::Socket socket = lan::connect_local(dest, error);
        if (!socket.valid()) return std::nullopt;
        tls->refresh_policy();
        auto channel = tls->backend->client_handshake(socket, tls->policy, &tls->last_peer, error);
        if (!channel) return std::nullopt;
        tls->verdict = channel->verdict();
        if (tls->trust_db != nullptr && tls->verdict == TlsVerdict::FirstContact) {
            auto recorded = tls->trust_db->record_tofu_peer(tls->last_peer.fingerprint,
                                                            tls->last_peer.public_key_hash, 0u);
            if (!recorded) {
                *error = "cannot persist TOFU peer: " + recorded.error().message;
                return std::nullopt;
            }
        }
        if (!channel->write_all(request, error)) return std::nullopt;
        raw = channel->read_all(error);
        if (raw.empty()) return std::nullopt;
    }
    auto response = parse_http_response(raw);
    if (!response) {
        *error = "malformed HTTP response";
        return std::nullopt;
    }
    return response;
}

int lan_check() {
    using namespace aster::sync;
    lan::LanLinkTransport link;
    if (link.open("8.8.8.8:53317") || link.last_error().find("egress denied") == std::string::npos) {
        std::fprintf(stderr, "lan-check: public destination was not denied before socket creation\n");
        return 1;
    }
    std::string ip;
    std::uint16_t port = 0;
    if (!lan::split_target("127.0.0.1:53317", &ip, &port) || ip != "127.0.0.1" ||
        port != kDefaultPort || lan::split_target("example.com:80", &ip, &port)) {
        std::fprintf(stderr, "lan-check: target parser accepted a hostname\n");
        return 1;
    }
    const HttpResponse ok;
    const auto decoded = parse_http_response(ok.serialize());
    if (!decoded || decoded->status != 200) {
        std::fprintf(stderr, "lan-check: HTTP response parsing failed\n");
        return 1;
    }
    // UDP 组播公告：复用 DeviceInfo DTO，magic 前缀、尺寸与版本校验
    DeviceInfo device;
    device.alias = "Aster Announcer";
    device.fingerprint = "aabbccdd";
    const std::string datagram = encode_announcement(device);
    const auto parsed_device = decode_announcement(datagram);
    if (!parsed_device || parsed_device->alias != device.alias ||
        parsed_device->fingerprint != device.fingerprint ||
        decode_announcement("NOTASTER/1\n" + device.encode()) ||
        decode_announcement(datagram + std::string(kMaxAnnouncementBytes, 'x')) ||
        evaluate_egress(make_ipv4(kMulticastGroup, kMulticastPort)) != EgressVerdict::Allow) {
        std::fprintf(stderr, "lan-check: multicast announcement layer failed\n");
        return 1;
    }
    std::printf("lan-check: PASS\n");
    std::printf("  egress gate      : global destination denied before connect()\n");
    std::printf("  addressing       : IPv4 literals only (no DNS / hostnames)\n");
    std::printf("  bounded listener : opt-in, explicit bind address, peer policy check\n");
    std::printf("  multicast        : ASTER/1 announcement DTO, bounded datagram, group ALLOW\n");
    return 0;
}

std::string ipv4_text(const aster::sync::Destination& dest) {
    std::string out;
    out += std::to_string(dest.bytes[0]);
    out.push_back('.');
    out += std::to_string(dest.bytes[1]);
    out.push_back('.');
    out += std::to_string(dest.bytes[2]);
    out.push_back('.');
    out += std::to_string(dest.bytes[3]);
    return out;
}

std::optional<aster::sync::InfoResponse> probe_info(const std::string& target, int timeout_ms,
                                                    std::string* error) {
    using namespace aster::sync;
    std::string ip;
    std::uint16_t port = 0;
    if (!lan::split_target(target, &ip, &port)) {
        *error = "invalid target (expected ipv4[:port])";
        return std::nullopt;
    }
    const Destination dest = make_ipv4(ip, port);
    if (dest.family != AddressFamily::IPv4) {
        *error = "invalid IPv4 literal";
        return std::nullopt;
    }
    auto socket = lan::connect_local_timeout(dest, timeout_ms, error);
    if (!socket.valid()) return std::nullopt;
    const std::string request = make_request("GET", kRouteInfo, {}, "application/json");
    if (!lan::send_all(socket, request, error)) return std::nullopt;
    const std::string raw = lan::receive_http(socket, error);
    if (raw.empty()) return std::nullopt;
    const auto response = parse_http_response(raw);
    if (!response || response->status != 200) {
        *error = "unexpected /info response";
        return std::nullopt;
    }
    const auto info = InfoResponse::decode(response->body);
    if (!info) {
        *error = "invalid /info body";
        return std::nullopt;
    }
    return info;
}

int lan_interfaces() {
    using namespace aster::sync;
    std::string error;
    const auto interfaces = lan::enumerate_interfaces(&error);
    if (!error.empty()) {
        std::fprintf(stderr, "lan-interfaces: %s\n", error.c_str());
        return 1;
    }
    std::printf("lan-interfaces: %zu IPv4 interface(s)\n", interfaces.size());
    for (const auto& iface : interfaces) {
        const InterfaceKind kind = classify_interface(iface);
        std::printf("  %-16s %s/%-2u %-17s %s%s\n", iface.name.c_str(),
                    ipv4_text(iface.address).c_str(), static_cast<unsigned>(iface.prefix_len),
                    std::string{interface_kind_name(kind)}.c_str(),
                    interface_usable(iface) ? "usable" : "blocked",
                    iface.up ? "" : " (down)");
    }
    const auto advertise = pick_advertise_address(interfaces);
    if (advertise) {
        std::printf("  advertise: %s (prefer private LAN, then link-local, then loopback)\n",
                    ipv4_text(*advertise).c_str());
    } else {
        std::printf("  advertise: none (no whitelisted interface is usable)\n");
    }
    return 0;
}

int lan_discover(int argc, char** argv) {
    using namespace aster::sync;
    bool scan = false;
    std::string cidr;
    unsigned long port = kDefaultPort;
    int timeout_ms = 150;
    std::vector<std::string> targets;
    for (int i = 2; i < argc; ++i) {
        const std::string_view arg = argv[i];
        if (arg == "--scan") {
            if (i + 2 >= argc) {
                std::fprintf(stderr, "lan-discover: --scan needs <cidr> <port>\n");
                return 2;
            }
            scan = true;
            cidr = argv[++i];
            port = std::strtoul(argv[++i], nullptr, 10);
        } else if (arg == "--timeout-ms") {
            if (i + 1 >= argc) {
                std::fprintf(stderr, "lan-discover: --timeout-ms needs a value\n");
                return 2;
            }
            const long value = std::strtol(argv[++i], nullptr, 10);
            if (value <= 0 || value > 5000) {
                std::fprintf(stderr, "lan-discover: timeout must be 1..5000 ms\n");
                return 2;
            }
            timeout_ms = static_cast<int>(value);
        } else {
            targets.emplace_back(arg);
        }
    }
    if (port == 0 || port > 65535ul) {
        std::fprintf(stderr, "lan-discover: invalid port\n");
        return 2;
    }
    if ((scan && !targets.empty()) || (!scan && targets.empty())) {
        std::fprintf(stderr, "lan-discover: use --scan <cidr> <port> or explicit ip[:port] targets\n");
        return 2;
    }

    std::size_t found = 0;
    if (scan) {
        Destination network;
        std::uint8_t prefix = 0;
        if (!parse_cidr(cidr, &network, &prefix)) {
            std::fprintf(stderr, "lan-discover: invalid CIDR %s\n", cidr.c_str());
            return 2;
        }
        if (prefix < 24u) {
            std::fprintf(stderr, "lan-discover: scan is limited to /24 or narrower\n");
            return 2;
        }
        std::string enum_error;
        const auto interfaces = lan::enumerate_interfaces(&enum_error);
        if (!enum_error.empty()) {
            std::fprintf(stderr, "lan-discover: %s\n", enum_error.c_str());
            return 1;
        }
        bool whitelisted = false;
        for (const auto& iface : interfaces) {
            if (!interface_usable(iface)) continue;
            if (same_subnet(iface.address, iface.prefix_len, network)) {
                whitelisted = true;
                break;
            }
        }
        if (!whitelisted) {
            std::fprintf(stderr, "lan-discover: %s is not on a whitelisted local interface\n",
                         cidr.c_str());
            return 1;
        }
        const auto hosts =
            subnet_hosts(network, prefix, static_cast<std::uint16_t>(port), 254u);
        if (hosts.empty()) {
            std::fprintf(stderr, "lan-discover: empty host list\n");
            return 2;
        }
        std::printf("lan-discover: scanning %s (%zu host(s), port %lu, timeout %d ms)\n",
                    cidr.c_str(), hosts.size(), port, timeout_ms);
        for (const auto& host : hosts) {
            const std::string target = ipv4_text(host) + ":" + std::to_string(port);
            std::string probe_error;
            const auto info = probe_info(target, timeout_ms, &probe_error);
            if (!info) continue;
            ++found;
            std::printf("  found  alias=%s target=%s fingerprint=%s version=%s\n",
                        info->alias.c_str(), target.c_str(), info->fingerprint.c_str(),
                        info->version.c_str());
        }
    } else {
        for (const auto& target : targets) {
            std::string probe_error;
            const auto info = probe_info(target, timeout_ms, &probe_error);
            if (!info) {
                std::fprintf(stderr, "  no device at %s (%s)\n", target.c_str(), probe_error.c_str());
                continue;
            }
            ++found;
            std::printf("  found  alias=%s target=%s fingerprint=%s version=%s\n",
                        info->alias.c_str(), target.c_str(), info->fingerprint.c_str(),
                        info->version.c_str());
        }
    }
    if (found == 0) {
        std::fprintf(stderr, "lan-discover: no device found\n");
        return 1;
    }
    std::printf("lan-discover: PASS (%zu device(s) found)\n", found);
    return 0;
}

int lan_register(const char* target, const char* alias, const char* fingerprint) {
    using namespace aster::sync;
    std::string ip;
    std::uint16_t port = 0;
    if (!lan::split_target(target, &ip, &port)) {
        std::fprintf(stderr, "lan-register: invalid target (expected ipv4[:port])\n");
        return 2;
    }
    const Destination dest = make_ipv4(ip, port);
    if (dest.family != AddressFamily::IPv4) {
        std::fprintf(stderr, "lan-register: invalid IPv4 literal\n");
        return 2;
    }
    std::string error;
    auto socket = lan::connect_local_timeout(dest, 3000, &error);
    if (!socket.valid()) {
        std::fprintf(stderr, "lan-register: %s\n", error.c_str());
        return 1;
    }
    DeviceInfo self;
    self.alias = alias;
    self.version = std::string{kProtocolVersion};
    self.device_type = "desktop";
    self.fingerprint = fingerprint;
    self.port = kDefaultPort;
    self.protocol = "https";
    self.download = false;
    self.announce = true;
    const std::string request =
        make_request("POST", kRouteRegister, self.encode(), "application/json");
    if (!lan::send_all(socket, request, &error)) {
        std::fprintf(stderr, "lan-register: %s\n", error.c_str());
        return 1;
    }
    const std::string raw = lan::receive_http(socket, &error);
    if (raw.empty()) {
        std::fprintf(stderr, "lan-register: %s\n", error.c_str());
        return 1;
    }
    const auto response = parse_http_response(raw);
    if (!response || response->status != 200) {
        std::fprintf(stderr, "lan-register: register rejected (%s)\n",
                     response ? response->reason.c_str() : "malformed HTTP response");
        return 1;
    }
    const auto remote = InfoResponse::decode(response->body);
    if (!remote) {
        std::fprintf(stderr, "lan-register: invalid register response body\n");
        return 1;
    }
    std::printf("lan-register: PASS (%s)\n", target);
    std::printf("  advertised      : alias=%s port=%u fingerprint=%s\n", self.alias.c_str(),
                static_cast<unsigned>(self.port), self.fingerprint.c_str());
    std::printf("  responded       : alias=%s fingerprint=%s version=%s\n",
                remote->alias.c_str(), remote->fingerprint.c_str(), remote->version.c_str());
    return 0;
}

int lan_guide() {
    std::printf(
        "aster-sync lan-guide — routerless hotspot guide (identical on Windows / macOS / Linux)\n"
        "\n"
        "1. Turn on a temporary hotspot on ONE device:\n"
        "   - Windows 10/11 : Settings > Network & Internet > Mobile hotspot  (turn on)\n"
        "   - macOS         : System Settings > General > Sharing > Internet Sharing\n"
        "                     (Share from Wi-Fi or Ethernet, 'To computers using' Wi-Fi)\n"
        "   - Linux         : nmcli device wifi hotspot ifname <wifi-iface>"
        " ssid AsterLink password <8+ chars>\n"
        "   - Phone         : enable Personal Hotspot\n"
        "2. Connect the other device to that same hotspot.\n"
        "3. On the receiving device:   aster-sync lan-interfaces   (pick the private LAN address)\n"
        "                              aster-sync lan-serve <local-ip> 53317 <out-dir>\n"
        "4. On the sending device:     aster-sync lan-discover --scan <receiver-subnet>/24 53317\n"
        "   or enter the receiver IP directly: aster-sync lan-discover <receiver-ip>:53317\n"
        "5. Send the payload:          aster-sync lan-send <receiver-ip>:53317"
        " <bundle.asterpack> <out-dir>\n"
        "\n"
        "Keep the hotspot up until the transfer completes; discovery, prepare, chunk and cancel\n"
        "all use the same LAN protocol on every platform.\n"
        "Optional (same LAN, no router): lan-announce / lan-listen use the bounded UDP\n"
        "multicast discovery window instead of the subnet scan above.\n");
    return 0;
}

int lan_announce(int argc, char** argv) {
    using namespace aster::sync;
    if (argc < 4) {
        print_help();
        return 2;
    }
    const std::size_t count = argc >= 6
        ? static_cast<std::size_t>(std::strtoull(argv[5], nullptr, 10)) : 3u;
    if (count == 0 || count > 10u) {
        std::fprintf(stderr, "lan-announce: count must be 1..10\n");
        return 2;
    }
    const Destination local = make_ipv4(argv[2], kMulticastPort);
    if (local.family != AddressFamily::IPv4) {
        std::fprintf(stderr, "lan-announce: invalid local IPv4 address\n");
        return 2;
    }
    DeviceInfo self;
    self.alias = argv[3];
    self.fingerprint = argc >= 5 ? argv[4] : "fp-announce";
    const std::string datagram = encode_announcement(self);
    const Destination group = make_ipv4(kMulticastGroup, kMulticastPort);
    if (!lan::init_stack()) {
        std::fprintf(stderr, "socket stack unavailable\n");
        return 1;
    }
    std::string error;
    const auto socket = lan::multicast_sender(local, &error);
    if (!socket.valid()) {
        std::fprintf(stderr, "lan-announce: %s\n", error.c_str());
        lan::shutdown_stack();
        return 1;
    }
    std::size_t sent = 0;
    for (std::size_t i = 0; i < count; ++i) {
        if (!lan::multicast_send(socket, group, datagram, &error)) {
            std::fprintf(stderr, "lan-announce: %s\n", error.c_str());
            lan::shutdown_stack();
            return 1;
        }
        ++sent;
    }
    lan::shutdown_stack();
    std::printf("lan-announce: PASS (%zu datagram(s) to %.*s:%u, TTL=1)\n", sent,
                static_cast<int>(kMulticastGroup.size()), kMulticastGroup.data(),
                static_cast<unsigned>(kMulticastPort));
    std::printf("  interface       : %s (whitelisted local address)\n", argv[2]);
    std::printf("  device          : alias=%s fingerprint=%s\n", self.alias.c_str(),
                self.fingerprint.c_str());
    return 0;
}

int lan_listen(int argc, char** argv) {
    using namespace aster::sync;
    if (argc < 3) {
        print_help();
        return 2;
    }
    const int timeout_ms = argc >= 4 ? static_cast<int>(std::strtol(argv[3], nullptr, 10)) : 3000;
    if (timeout_ms <= 0 || timeout_ms > 30000) {
        std::fprintf(stderr, "lan-listen: timeout must be 1..30000 ms\n");
        return 2;
    }
    const Destination local = make_ipv4(argv[2], kMulticastPort);
    const Destination group = make_ipv4(kMulticastGroup, kMulticastPort);
    if (local.family != AddressFamily::IPv4 || evaluate_egress(group) != EgressVerdict::Allow) {
        std::fprintf(stderr, "lan-listen: invalid local address / multicast group\n");
        return 2;
    }
    if (!lan::init_stack()) {
        std::fprintf(stderr, "socket stack unavailable\n");
        return 1;
    }
    std::string error;
    const auto socket = lan::multicast_listener(local, group, timeout_ms, &error);
    if (!socket.valid()) {
        std::fprintf(stderr, "lan-listen: %s\n", error.c_str());
        lan::shutdown_stack();
        return 1;
    }
    std::printf("lan-listen: bounded discovery window %d ms on %.*s:%u\n", timeout_ms,
                static_cast<int>(kMulticastGroup.size()), kMulticastGroup.data(),
                static_cast<unsigned>(kMulticastPort));
    std::vector<std::string> seen;
    std::size_t datagrams = 0;
    const std::size_t max_packets = 64u;
    while (datagrams < max_packets) {
        Destination peer{};
        const std::string payload = lan::multicast_receive(socket, &peer, &error);
        if (payload.empty()) break;
        ++datagrams;
        const auto device = decode_announcement(payload);
        if (!device) {
            std::fprintf(stderr, "lan-listen: malformed announcement discarded\n");
            continue;
        }
        const std::string key = device->fingerprint + ":" + std::to_string(device->port);
        if (std::find(seen.begin(), seen.end(), key) != seen.end()) continue;
        seen.push_back(key);
        std::printf("  device          : alias=%s fingerprint=%s port=%u from %s\n",
                    device->alias.c_str(), device->fingerprint.c_str(),
                    static_cast<unsigned>(device->port), ipv4_text(peer).c_str());
    }
    lan::shutdown_stack();
    std::printf("lan-listen: PASS (%zu datagram(s), %zu unique device(s))\n",
                datagrams, seen.size());
    return 0;
}

int lan_serve(int argc, char** argv) {
    if (argc < 5) {
        print_help();
        return 2;
    }
    const unsigned long port = std::strtoul(argv[3], nullptr, 10);
    if (port == 0 || port > 65535ul) {
        std::fprintf(stderr, "lan-serve: invalid port\n");
        return 2;
    }
    const std::size_t max_requests = argc >= 6
        ? static_cast<std::size_t>(std::strtoull(argv[5], nullptr, 10)) : 256u;
    if (max_requests == 0) {
        std::fprintf(stderr, "lan-serve: max-requests must be positive\n");
        return 2;
    }
    aster::sync::lan::LanSyncServer server{"Aster LAN Receiver", "fp-lan-receiver", argv[4]};
    return server.serve(argv[2], static_cast<std::uint16_t>(port), max_requests);
}

int lan_send(const char* target, const char* bundle_path, const char* out_dir,
             std::size_t break_after, TlsClient* tls);

int tls_contract() {
    const std::string vector = aster::sync::tls_conformance_vector();
    std::printf("%s\n", vector.c_str());
    return 0;
}

int tls_identity(int argc, char** argv) {
    if (argc < 4) {
        print_help();
        return 2;
    }
    const std::string alias = argc >= 5 ? argv[4] : argv[3];
    auto backend = aster::sync::platform::make_tls_backend(argv[2]);
    aster::sync::platform::TlsIdentity identity;
    std::string error;
    if (!backend->ensure_identity(argv[3], alias, &identity, &error)) {
        std::fprintf(stderr, "tls-identity: %s\n", error.c_str());
        return 1;
    }
    std::printf("tls-identity: backend=%s keystore=%s\n", backend->backend_name().c_str(),
                backend->keystore_name().c_str());
    std::printf("  deviceId      : %s\n", identity.device_id.c_str());
    std::printf("  alias         : %s\n", identity.alias.c_str());
    std::printf("  fingerprint   : %s\n", identity.fingerprint.c_str());
    std::printf("  publicKeyHash : %s\n", identity.public_key_hash.c_str());
    std::printf("  contract      : mTLS %.*s / %.*s / pin=SPKI-SHA256\n",
                static_cast<int>(aster::sync::kTlsContractVersion.size()),
                aster::sync::kTlsContractVersion.data(),
                static_cast<int>(aster::sync::kTlsMinVersion.size()),
                aster::sync::kTlsMinVersion.data());
    std::printf("tls-identity: PASS\n");
    return 0;
}

std::optional<aster::sync::TrustDatabase> load_trust_db(const char* path);

int lan_serve_tls(int argc, char** argv) {
    // lan-serve-tls <keystore> <device-id> <alias> <bind-ip> <port> <out-dir>
    //               [max-requests] [peer-pin|tofu] [trust.db] [prefs.db]
    //               [library-root] [doc-name]
    if (argc < 8) {
        print_help();
        return 2;
    }
    const unsigned long port = std::strtoul(argv[6], nullptr, 10);
    if (port == 0 || port > 65535ul) {
        std::fprintf(stderr, "lan-serve-tls: invalid port\n");
        return 2;
    }
    const std::size_t max_requests = argc >= 9
        ? static_cast<std::size_t>(std::strtoull(argv[8], nullptr, 10)) : 256u;
    if (max_requests == 0) {
        std::fprintf(stderr, "lan-serve-tls: max-requests must be positive\n");
        return 2;
    }
    auto backend = aster::sync::platform::make_tls_backend(argv[2]);
    aster::sync::platform::TlsIdentity identity;
    std::string error;
    if (!backend->ensure_identity(argv[3], argv[4], &identity, &error)) {
        std::fprintf(stderr, "lan-serve-tls: %s\n", error.c_str());
        return 1;
    }
    std::optional<aster::sync::TrustDatabase> db;
    if (argc >= 11) {
        db = load_trust_db(argv[10]);
        if (!db) return 1;
        auto bound = db->bind_tls_identity(identity.fingerprint, identity.public_key_hash,
                                           identity.alias);
        if (!bound) {
            std::fprintf(stderr, "lan-serve-tls: %s\n", bound.error().message.c_str());
            return 1;
        }
    }
    aster::sync::TlsPeerPolicy policy;
    if (argc >= 10 && std::strcmp(argv[9], "tofu") != 0) {
        policy.expected_pin = argv[9];
    } else {
        policy.allow_first_contact = true;
    }
    std::printf("lan-serve-tls: identity %s pin=%s backend=%s\n", identity.device_id.c_str(),
                identity.public_key_hash.c_str(), backend->backend_name().c_str());
    aster::sync::lan::LanSyncServer server{identity.alias, identity.public_key_hash, argv[7]};
    std::optional<aster::sync::PrefsDatabase> prefs_db;
    std::optional<aster::sync::PrefsSyncExchange> prefs_sync;
    if (argc >= 12 && argv[11][0] != '\0') {
        prefs_db.emplace(argv[11], identity.device_id);
        const auto loaded = prefs_db->load();
        if (!loaded) {
            std::fprintf(stderr, "lan-serve-tls: prefs load failed: %s\n",
                         loaded.error().message.c_str());
            return 1;
        }
        prefs_sync.emplace(&*prefs_db);
        server.set_prefs_sync(&*prefs_sync);
    }
    std::optional<aster::sync::SyncLibrary> library;
    if (argc >= 14 && argv[12][0] != '\0' && argv[13][0] != '\0') {
        library.emplace(argv[12]);
        const auto loaded = library->load();
        if (!loaded) {
            std::fprintf(stderr, "lan-serve-tls: library load failed: %s\n",
                         loaded.error().message.c_str());
            return 1;
        }
        server.set_library(&*library, argv[13]);
    }
    return server.serve_tls(argv[5], static_cast<std::uint16_t>(port), max_requests,
                            backend.get(), policy, db ? &*db : nullptr);
}

int lan_send_tls(int argc, char** argv) {
    // lan-send-tls <keystore> <device-id> <alias> <ip:port> <bundle> <out-dir>
    //              [break-after] [peer-pin|tofu] [trust.db]
    if (argc < 8) {
        print_help();
        return 2;
    }
    auto backend = aster::sync::platform::make_tls_backend(argv[2]);
    aster::sync::platform::TlsIdentity identity;
    std::string error;
    if (!backend->ensure_identity(argv[3], argv[4], &identity, &error)) {
        std::fprintf(stderr, "lan-send-tls: %s\n", error.c_str());
        return 1;
    }
    std::optional<aster::sync::TrustDatabase> db;
    if (argc >= 11) {
        db = load_trust_db(argv[10]);
        if (!db) return 1;
        auto bound = db->bind_tls_identity(identity.fingerprint, identity.public_key_hash,
                                           identity.alias);
        if (!bound) {
            std::fprintf(stderr, "lan-send-tls: %s\n", bound.error().message.c_str());
            return 1;
        }
    }
    TlsClient tls;
    tls.backend = backend.get();
    tls.trust_db = db ? &*db : nullptr;
    const bool pinned = argc >= 10 && std::strcmp(argv[9], "tofu") != 0;
    if (pinned) {
        tls.policy.expected_pin = argv[9];
    } else {
        tls.policy.allow_first_contact = true;
    }
    const std::size_t break_after = argc >= 9
        ? static_cast<std::size_t>(std::strtoull(argv[8], nullptr, 10)) : 0u;
    const int rc = lan_send(argv[5], argv[6], argv[7], break_after, &tls);
    if (rc == 0) {
        std::printf("  tls             : %s / %s, mutual auth TLS 1.3\n",
                    backend->backend_name().c_str(), backend->keystore_name().c_str());
        if (db) {
            std::printf("  trust.db        : %s (%zu trusted pins, %zu revoked)\n",
                        db->path().c_str(), db->trusted_pins().size(),
                        db->revoked_pins().size());
        }
        if (pinned) {
            std::printf("  pin             : pinned peer SPKI matches %s\n",
                        tls.last_peer.public_key_hash.c_str());
        } else {
            std::printf("  first contact   : peer %s pin %s recorded for TOFU\n",
                        tls.last_peer.device_id.c_str(), tls.last_peer.public_key_hash.c_str());
        }
    }
    return rc;
}

int prefs_sync_tls(int argc, char** argv) {
    // prefs-sync-tls <keystore> <device-id> <alias> <ip:port> <prefs.db>
    //                [peer-pin|tofu] [trust.db]
    using namespace aster::sync;
    if (argc < 7) {
        print_help();
        return 2;
    }
    auto backend = platform::make_tls_backend(argv[2]);
    platform::TlsIdentity identity;
    std::string error;
    if (!backend->ensure_identity(argv[3], argv[4], &identity, &error)) {
        std::fprintf(stderr, "prefs-sync-tls: %s\n", error.c_str());
        return 1;
    }
    std::optional<TrustDatabase> db;
    if (argc >= 9 && argv[8][0] != '\0') {
        db = load_trust_db(argv[8]);
        if (!db) return 1;
        auto bound = db->bind_tls_identity(identity.fingerprint, identity.public_key_hash,
                                           identity.alias);
        if (!bound) {
            std::fprintf(stderr, "prefs-sync-tls: %s\n", bound.error().message.c_str());
            return 1;
        }
    }
    PrefsDatabase prefs(argv[6], identity.device_id);
    const auto loaded = prefs.load();
    if (!loaded) {
        std::fprintf(stderr, "prefs-sync-tls: prefs load failed: %s\n",
                     loaded.error().message.c_str());
        return 1;
    }
    std::size_t device_entries = 0;
    std::size_t user_entries = 0;
    for (const auto& [key, entry] : prefs.store().entries()) {
        (void)key;
        if (entry.scope == PrefScope::Device) ++device_entries;
        else ++user_entries;
    }
    const std::string request_body = prefs.export_user_bundle();

    TlsClient tls;
    tls.backend = backend.get();
    tls.trust_db = db ? &*db : nullptr;
    const bool pinned = argc >= 8 && std::strcmp(argv[7], "tofu") != 0;
    if (pinned) {
        tls.policy.expected_pin = argv[7];
    } else {
        tls.policy.allow_first_contact = true;
    }
    const auto response = lan_exchange(
        argv[5], make_request("POST", kRoutePrefsSync, request_body, "application/json"),
        &error, &tls);
    if (!response || response->status != 200) {
        std::fprintf(stderr, "prefs-sync-tls: /prefs-sync failed (%s)\n", error.c_str());
        return 1;
    }
    PrefsSyncExchange client(&prefs);
    const std::int64_t now_ms = static_cast<std::int64_t>(
        std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::system_clock::now().time_since_epoch()).count());
    const auto applied = client.apply_response(*response, now_ms);
    if (!applied) {
        std::fprintf(stderr, "prefs-sync-tls:merge failed: %s\n", applied.error().message.c_str());
        return 1;
    }
    std::printf("prefs-sync-tls: PASS (sent %zu user field(s), applied %zu field(s), "
                "device-scope kept local: %zu, tls=%s / %s)\n",
                user_entries, applied.value(), device_entries,
                backend->backend_name().c_str(), backend->keystore_name().c_str());
    if (db) {
        std::printf("  trust.db        : %s (%zu trusted pins, %zu revoked)\n",
                    db->path().c_str(), db->trusted_pins().size(), db->revoked_pins().size());
    }
    return 0;
}

int lan_repack(const char* out_dir, const char* out_pack) {
    using aster::base::ByteBuffer;
    using aster::base::ByteView;
    using namespace aster::sync;
    ByteBuffer manifest;
    if (!read_file((std::string{out_dir} + "/manifest.json").c_str(), manifest)) {
        std::fprintf(stderr, "lan-repack: receiver manifest missing\n");
        return 1;
    }
    aster::format::OpcPackage package;
    aster::format::OpcPart mf;
    mf.name = std::string{kBundleManifestName};
    mf.bytes = manifest;
    if (!package.add_part(std::move(mf))) {
        std::fprintf(stderr, "lan-repack: cannot add manifest part\n");
        return 1;
    }
    const std::filesystem::path chunk_dir = std::filesystem::path{out_dir} / "chunks";
    std::error_code ec;
    std::size_t count = 0;
    for (const auto& entry : std::filesystem::directory_iterator(chunk_dir, ec)) {
        if (ec || !entry.is_regular_file()) continue;
        ByteBuffer bytes;
        if (!read_file(entry.path().string().c_str(), bytes)) {
            std::fprintf(stderr, "lan-repack: cannot read %s\n", entry.path().string().c_str());
            return 1;
        }
        aster::format::OpcPart part;
        part.name = std::string{kBundleChunkPrefix} + entry.path().filename().string();
        part.bytes = std::move(bytes);
        if (!package.add_part(std::move(part))) {
            std::fprintf(stderr, "lan-repack: duplicate chunk part\n");
            return 1;
        }
        ++count;
    }
    if (ec) {
        std::fprintf(stderr, "lan-repack: chunk directory unreadable\n");
        return 1;
    }
    const auto packed = aster::format::default_opc_container().pack(package);
    if (!packed) {
        std::fprintf(stderr, "lan-repack: pack failed: %s\n", packed.error().message.c_str());
        return 1;
    }
    if (!write_file(out_pack, packed.value())) {
        std::fprintf(stderr, "lan-repack: cannot write %s\n", out_pack);
        return 1;
    }
    const auto check = read_bundle(ByteView{packed.value().data(), packed.value().size()});
    if (!check) {
        std::fprintf(stderr, "lan-repack: reassembled bundle invalid: %s\n",
                     check.error().message.c_str());
        return 1;
    }
    std::printf("lan-repack: PASS (%s)\n", out_pack);
    std::printf("  parts           : %zu OPC parts, %zu manifest + %zu CAS chunks\n",
                check.value().manifest.parts.size(), std::size_t{1}, count);
    std::printf("  verified        : every chunk and every part SHA-256\n");
    return 0;
}

int lan_send(const char* target, const char* bundle_path, const char* out_dir,
             std::size_t break_after, TlsClient* tls = nullptr) {
    using aster::base::ByteBuffer;
    using aster::base::ByteView;
    using namespace aster::sync;
    ByteBuffer raw;
    if (!read_file(bundle_path, raw)) {
        std::fprintf(stderr, "cannot read %s\n", bundle_path);
        return 1;
    }
    const auto view = read_bundle(ByteView{raw.data(), raw.size()});
    if (!view) {
        std::fprintf(stderr, "bundle validation failed: %s\n", view.error().message.c_str());
        return 1;
    }
    auto container = aster::format::default_opc_container().unpack(
        ByteView{raw.data(), raw.size()});
    if (!container) {
        std::fprintf(stderr, "bundle unpack failed: %s\n", container.error().message.c_str());
        return 1;
    }
    const auto* mf = container.value().part(kBundleManifestName);
    if (mf == nullptr) {
        std::fprintf(stderr, "bundle manifest part missing\n");
        return 1;
    }
    const std::string manifest_bytes{
        reinterpret_cast<const char*>(mf->bytes.data()), mf->bytes.size()};
    // 清单本身也是一个 CAS 块：hash 即其内容 SHA-256，无需新增线协议字段或路由。
    const std::string manifest_hash = aster::base::sha256(manifest_bytes).hex();
    std::vector<std::string> hashes{manifest_hash};
    std::size_t total = 0;
    for (const auto& [hash, bytes] : view.value().chunks) {
        hashes.push_back(hash);
        total += bytes.size();
    }
    auto payload_of = [&](std::string_view hash) -> std::optional<std::string> {
        if (hash == manifest_hash) return manifest_bytes;
        const auto it = view.value().chunks.find(hash);
        if (it == view.value().chunks.end()) return std::nullopt;
        return std::string{reinterpret_cast<const char*>(it->second.data()), it->second.size()};
    };

    std::string error;
    const auto info = lan_exchange(target, make_request("GET", kRouteInfo, {}, "application/json"), &error, tls);
    if (!info || info->status != 200 || !InfoResponse::decode(info->body)) {
        std::fprintf(stderr, "lan-send: GET /info failed (%s)\n", error.c_str());
        return 1;
    }

    // 始终提交完整哈希列表：deterministic sessionId 保证幂等重试落在同一会话。
    PrepareSyncRequest prep;
    prep.sender_fingerprint = "lan-client";
    prep.missing_hashes = hashes;
    prep.version_vector = {{"lan-client", 1}};
    const auto prepared = lan_exchange(
        target, make_request("POST", kRoutePrepareSync, prep.encode(), "application/json"), &error, tls);
    if (!prepared || prepared->status != 200) {
        std::fprintf(stderr, "lan-send: prepare-sync failed (%s)\n", error.c_str());
        return 1;
    }
    const auto granted = PrepareSyncResponse::decode(prepared->body);
    if (!granted || granted->granted_hashes.size() != granted->tokens.size()) {
        std::fprintf(stderr, "lan-send: invalid prepare-sync response\n");
        return 1;
    }
    for (std::size_t i = 0; i < granted->granted_hashes.size(); ++i) {
        const auto& hash = granted->granted_hashes[i];
        if (std::find(hashes.begin(), hashes.end(), hash) == hashes.end() ||
            granted->tokens[i] != chunk_token(granted->session_id, hash)) {
            std::fprintf(stderr, "lan-send: non-deterministic chunk ticket\n");
            return 1;
        }
    }

    const bool verify = out_dir != nullptr && out_dir[0] != '\0';
    std::size_t sent = 0;
    std::size_t sent_bytes = 0;
    for (std::size_t i = 0; i < granted->granted_hashes.size(); ++i) {
        if (break_after > 0 && sent >= break_after) {
            std::printf("lan-send: simulated disconnect after %zu chunk(s) (session %s kept)\n",
                        sent, granted->session_id.c_str());
            return 0;
        }
        const auto& hash = granted->granted_hashes[i];
        const auto body = payload_of(hash);
        if (!body) {
            std::fprintf(stderr, "lan-send: unknown granted hash\n");
            return 1;
        }
        const std::string route = std::string{kRouteChunk} + "?hash=" + hash +
                                  "&token=" + granted->tokens[i] +
                                  "&session=" + granted->session_id;
        const auto reply = lan_exchange(
            target, make_request("POST", route, *body, "application/octet-stream"), &error, tls);
        if (!reply || reply->status != 200) {
            std::fprintf(stderr, "lan-send: chunk %zu failed (%s)\n", i, error.c_str());
            return 1;
        }
        if (hash != manifest_hash) sent_bytes += body->size();
        ++sent;
    }
    const auto cancelled = lan_exchange(
        target, make_request("POST", kRouteCancel, "{}", "application/json"), &error, tls);
    if (!cancelled || cancelled->status != 200) {
        std::fprintf(stderr, "lan-send: cancel failed (%s)\n", error.c_str());
        return 1;
    }

    if (verify) {
        ByteBuffer received_manifest;
        if (!read_file((std::string{out_dir} + "/manifest.json").c_str(), received_manifest) ||
            std::string{reinterpret_cast<const char*>(received_manifest.data()),
                        received_manifest.size()} != manifest_bytes) {
            std::fprintf(stderr, "lan-send: receiver manifest differs\n");
            return 1;
        }
        const std::string manifest_path = std::string{out_dir} + "/received.json";
        std::ifstream in{manifest_path, std::ios::binary};
        const std::string text{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
        const auto receipt = Json::parse(text);
        const auto* chunks = receipt ? receipt->find("chunks") : nullptr;
        const auto* mh = receipt ? receipt->find("manifestHash") : nullptr;
        if (chunks == nullptr || chunks->type() != JsonType::Array ||
            chunks->as_array().size() != hashes.size() - 1 ||
            mh == nullptr || mh->type() != JsonType::Str || mh->as_string() != manifest_hash) {
            std::fprintf(stderr, "lan-send: receiver manifest is incomplete\n");
            return 1;
        }
        for (const auto& [hash, bytes] : view.value().chunks) {
            ByteBuffer received;
            const std::string path = std::string{out_dir} + "/chunks/" + hash;
            if (!read_file(path.c_str(), received) ||
                std::string{reinterpret_cast<const char*>(received.data()), received.size()} !=
                    std::string{reinterpret_cast<const char*>(bytes.data()), bytes.size()}) {
                std::fprintf(stderr, "lan-send: received chunk differs: %s\n", hash.c_str());
                return 1;
            }
        }
    }
    std::printf("lan-send: PASS (%s)\n", target);
    std::printf("  route           : info → prepare-sync → %zu chunk(s) → cancel\n", sent);
    std::printf("  manifest        : transferred as CAS block %s\n", manifest_hash.substr(0, 16).c_str());
    std::printf("  tokens          : deterministic sha256(session:hash), verified\n");
    std::printf("  sent this run   : %zu bytes (%zu of original OPC CAS bytes)\n", sent_bytes, total);
    if (verify) std::printf("  receiver        : manifest + every chunk byte-identical\n");
    return 0;
}

std::string generate_device_id(std::string_view alias) {
    std::random_device rd;
    std::string seed;
    for (int i = 0; i < 8; ++i) seed += std::to_string(rd());
    seed.push_back('|');
    seed.append(alias);
    seed.push_back('|');
    seed += std::to_string(std::chrono::steady_clock::now().time_since_epoch().count());
    return aster::base::sha256(
               reinterpret_cast<const std::uint8_t*>(seed.data()), seed.size())
        .hex()
        .substr(0, 32);
}

std::optional<aster::sync::TrustDatabase> load_trust_db(const char* path) {
    aster::sync::TrustDatabase db{path};
    auto loaded = db.load();
    if (!loaded) {
        std::fprintf(stderr, "trust.db load failed: %s\n", loaded.error().message.c_str());
        return std::nullopt;
    }
    return db;
}

std::uint64_t now_steady_ms() {
    return static_cast<std::uint64_t>(
        std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now().time_since_epoch()).count());
}

int oob_contract() {
    std::printf("%s\n", aster::sync::oob_conformance_vector().c_str());
    return 0;
}

int bt_oob_info() {
    auto backend = aster::sync::platform::make_bluetooth_oob_backend();
    std::printf("bt-oob-info: backend=%s channel=%u magic=%.*s digits=%zu\n",
                backend->backend_name().c_str(), aster::sync::kRfcommDefaultChannel,
                static_cast<int>(aster::sync::kOobFrameMagic.size()),
                aster::sync::kOobFrameMagic.data(), aster::sync::kOobCodeDigits);
    return 0;
}

/// 内存双工链路：两端并发执行，让同一套 exchange_oob_frames 在无蓝牙硬件时也能完整自检。
struct MemoryChannel {
    std::mutex mu;
    std::condition_variable cv;
    std::deque<std::string> queue;

    bool write(std::string_view frame, std::string* error) {
        if (frame.size() > aster::sync::kOobMaxFrameBytes) {
            *error = "OOB frame too large";
            return false;
        }
        {
            std::lock_guard<std::mutex> lock{mu};
            queue.push_back(std::string{frame});
        }
        cv.notify_one();
        return true;
    }
    bool read(std::string* frame, std::string* error) {
        std::unique_lock<std::mutex> lock{mu};
        if (!cv.wait_for(lock, std::chrono::seconds {3}, [this] { return !queue.empty(); })) {
            *error = "OOB peer timed out";
            return false;
        }
        *frame = std::move(queue.front());
        queue.pop_front();
        return true;
    }
};

struct MemoryDuplex {
    MemoryChannel a_to_b;
    MemoryChannel b_to_a;
};

std::string tamper_oob_code(std::string frame) {
    const std::string needle = "\"code\":\"";
    const std::size_t pos = frame.find(needle);
    if (pos == std::string::npos) return frame;
    const std::size_t start = pos + needle.size();
    if (start + 6u > frame.size()) return frame;
    const std::string replacement = frame.substr(start, 6u) == "000000" ? "999999" : "000000";
    frame.replace(start, 6u, replacement);
    return frame;
}

int oob_check(const char* keystore_dir, const char* trust_db_path) {
    using namespace aster::sync;
    auto backend = platform::make_tls_backend(keystore_dir);
    platform::TlsIdentity local_a;
    platform::TlsIdentity local_b;
    std::string error;
    if (!backend->ensure_identity("oob-a", "OOB A", &local_a, &error) ||
        !backend->ensure_identity("oob-b", "OOB B", &local_b, &error)) {
        std::fprintf(stderr, "oob-check: TLS identity unavailable: %s\n", error.c_str());
        return 1;
    }
    const std::string nonce = platform::make_oob_nonce();
    MemoryDuplex wire;
    platform::OobResult result_a;
    platform::OobResult result_b;
    std::string error_a;
    std::string error_b;
    const platform::OobRead read_a = [&wire](std::string* frame, std::string* err) {
        return wire.b_to_a.read(frame, err);
    };
    const platform::OobWrite write_a = [&wire](std::string_view frame, std::string* err) {
        return wire.a_to_b.write(frame, err);
    };
    const platform::OobRead read_b = [&wire](std::string* frame, std::string* err) {
        return wire.a_to_b.read(frame, err);
    };
    const platform::OobWrite write_b = [&wire](std::string_view frame, std::string* err) {
        return wire.b_to_a.write(frame, err);
    };
    std::thread peer_a([&] {
        (void)platform::exchange_oob_frames(read_a, write_a, local_a, nonce, &result_a, &error_a);
    });
    const bool ok_b = platform::exchange_oob_frames(read_b, write_b, local_b, nonce, &result_b,
                                                   &error_b);
    peer_a.join();
    if (!ok_b || error_a.empty() == false ||
        result_a.verdict != OobVerdict::Match || result_b.verdict != OobVerdict::Match) {
        std::fprintf(stderr, "oob-check: exchange failed: %s / %s\n", error_a.c_str(),
                     error_b.c_str());
        return 1;
    }
    if (result_a.code != result_b.code || !is_oob_code(result_a.code) ||
        result_a.peer.public_key_hash != local_b.public_key_hash ||
        result_b.peer.public_key_hash != local_a.public_key_hash ||
        result_a.verdict != OobVerdict::Match || result_b.verdict != OobVerdict::Match) {
        std::fprintf(stderr, "oob-check: mutual numeric comparison failed\n");
        return 1;
    }
    std::printf("oob-check: numeric code %s matches on both peers\n", result_a.code.c_str());
    std::printf("  A sees B : %s / pin %s\n", result_a.peer.device_id.c_str(),
                result_a.peer.public_key_hash.c_str());
    std::printf("  B sees A : %s / pin %s\n", result_b.peer.device_id.c_str(),
                result_b.peer.public_key_hash.c_str());

    // 通过 OOB 的 SPKI pin 必须能写入 trust.db 并驱动 mTLS 信任集合。
    const std::string db_a = std::string{trust_db_path} + ".a";
    const std::string db_b = std::string{trust_db_path} + ".b";
    auto trust_a = load_trust_db(db_a.c_str());
    auto trust_b = load_trust_db(db_b.c_str());
    if (!trust_a || !trust_b) return 1;
    auto init_a = trust_a->create_identity(local_a.device_id, local_a.alias);
    auto init_b = trust_b->create_identity(local_b.device_id, local_b.alias);
    if (!init_a || !init_b) {
        std::fprintf(stderr, "oob-check: trust.db identity failed\n");
        return 1;
    }
    auto bind_a = trust_a->bind_tls_identity(local_a.fingerprint, local_a.public_key_hash,
                                             local_a.alias);
    auto bind_b = trust_b->bind_tls_identity(local_b.fingerprint, local_b.public_key_hash,
                                             local_b.alias);
    if (!bind_a || !bind_b) {
        std::fprintf(stderr, "oob-check: trust.db TLS binding failed\n");
        return 1;
    }
    const std::uint64_t now_ms = now_steady_ms();
    auto rec_a = trust_a->record_tofu_peer(result_a.peer.fingerprint,
                                           result_a.peer.public_key_hash, now_ms);
    auto rec_b = trust_b->record_tofu_peer(result_b.peer.fingerprint,
                                           result_b.peer.public_key_hash, now_ms);
    if (!rec_a || !rec_b) {
        std::fprintf(stderr, "oob-check: trust.db record failed: %s / %s\n",
                     rec_a ? "" : rec_a.error().message.c_str(),
                     rec_b ? "" : rec_b.error().message.c_str());
        return 1;
    }
    const bool pins_ok =
        std::find(trust_a->trusted_pins().begin(), trust_a->trusted_pins().end(),
                  local_b.public_key_hash) != trust_a->trusted_pins().end() &&
        std::find(trust_b->trusted_pins().begin(), trust_b->trusted_pins().end(),
                  local_a.public_key_hash) != trust_b->trusted_pins().end();
    if (!pins_ok) {
        std::fprintf(stderr, "oob-check: persisted pins do not match TLS identities\n");
        return 1;
    }

    // 负向：篡改 confirm 帧的 6 位数字码 / 重放不同 nonce 必须拒绝。
    OobPairingSession session_a(local_a.device_id, local_a.alias, local_a.fingerprint,
                                local_a.public_key_hash, nonce);
    OobPairingSession session_b(local_b.device_id, local_b.alias, local_b.fingerprint,
                                local_b.public_key_hash, nonce);
    OobOffer peer_offer;
    peer_offer.device_id = local_b.device_id;
    peer_offer.alias = local_b.alias;
    peer_offer.certificate_fingerprint = local_b.fingerprint;
    peer_offer.spki_pin = local_b.public_key_hash;
    peer_offer.nonce = nonce;
    std::string peer_frame;
    std::string confirm_frame;
    std::string wrong_confirm_code;
    const auto offer_ok = encode_oob_offer(peer_offer, &peer_frame);
    const auto offer_verdict = session_a.accept_peer_offer(peer_frame, nullptr);
    const auto confirm_ok = encode_oob_confirm(session_a.expected_code(local_b.public_key_hash),
                                               &confirm_frame);
    const std::string tampered_frame = tamper_oob_code(confirm_frame);
    const auto tampered_verdict = decode_oob_confirm(tampered_frame, &wrong_confirm_code);
    const auto numeric_verdict = session_a.confirm_numeric_code(wrong_confirm_code);
    if (!offer_ok || offer_verdict != OobVerdict::Match || !confirm_ok ||
        tampered_verdict != OobVerdict::Match || numeric_verdict != OobVerdict::Mismatch) {
        std::fprintf(stderr,
                     "oob-check: tampered numeric code was not rejected (offer=%d/%s confirm=%d "
                     "tampered=%s/%s numeric=%s)\n",
                     offer_ok ? 1 : 0, std::string{oob_verdict_name(offer_verdict)}.c_str(),
                     confirm_ok ? 1 : 0, tampered_frame.c_str(),
                     std::string{oob_verdict_name(tampered_verdict)}.c_str(),
                     std::string{oob_verdict_name(numeric_verdict)}.c_str());
        return 1;
    }
    auto wrong_nonce = peer_offer;
    wrong_nonce.nonce = std::string(32u, 'f');
    std::string wrong_nonce_frame;
    if (!encode_oob_offer(wrong_nonce, &wrong_nonce_frame) ||
        session_b.accept_peer_offer(wrong_nonce_frame, nullptr) != OobVerdict::NonceMismatch) {
        std::fprintf(stderr, "oob-check: replayed nonce was not rejected\n");
        return 1;
    }
    std::printf("oob-check: PASS (OOB 6-digit binding persisted to both trust.db files)\n");
    return 0;
}

int bt_oob_run(int argc, char** argv, bool serve) {
    // <bdaddr|any> <channel> <keystore> <device-id> <alias> <trust.db> <timeout-ms> <confirm-code>
    if (argc < 10) {
        print_help();
        return 2;
    }
    const char* address = argv[2];
    const unsigned long channel = std::strtoul(argv[3], nullptr, 10);
    const unsigned long timeout_ms = std::strtoul(argv[8], nullptr, 10);
    const std::string confirm_code = argv[9];
    if (channel == 0ul || channel > 30ul || timeout_ms == 0ul ||
        !aster::sync::is_oob_code(confirm_code)) {
        std::fprintf(stderr, "bt-oob: invalid channel / timeout / 6-digit confirm-code\n");
        return 2;
    }
    auto tls = aster::sync::platform::make_tls_backend(argv[4]);
    auto bt = aster::sync::platform::make_bluetooth_oob_backend();
    aster::sync::platform::OobResult result;
    std::string error;
    const bool ok = serve
        ? bt->serve_once(address, static_cast<unsigned>(channel), *tls, argv[5], argv[6],
                         static_cast<int>(timeout_ms), &result, &error)
        : bt->connect_once(address, static_cast<unsigned>(channel), *tls, argv[5], argv[6],
                           static_cast<int>(timeout_ms), &result, &error);
    if (!ok) {
        std::fprintf(stderr, "bt-oob: %s\n", error.c_str());
        return 1;
    }
    if (result.code != confirm_code || aster::sync::compare_oob_code(result.code, result.peer_code) !=
                                           aster::sync::OobVerdict::Match) {
        std::fprintf(stderr, "bt-oob: 6-digit comparison failed (expected %s, shown %s / %s)\n",
                     result.code.c_str(), confirm_code.c_str(), result.peer_code.c_str());
        return 1;
    }
    auto db = load_trust_db(argv[7]);
    if (!db) return 1;
    auto recorded = db->record_tofu_peer(result.peer.fingerprint, result.peer.public_key_hash,
                                         now_steady_ms());
    if (!recorded) {
        std::fprintf(stderr, "bt-oob: trust.db record failed: %s\n",
                     recorded.error().message.c_str());
        return 1;
    }
    std::printf("bt-oob: PASS (backend=%s, numeric code %s)\n", bt->backend_name().c_str(),
                result.code.c_str());
    std::printf("  peer        : %s (%s)\n", result.peer.device_id.c_str(),
                result.peer.alias.c_str());
    std::printf("  pinned SPKI : %s\n", result.peer.public_key_hash.c_str());
    return 0;
}

int trust_init(const char* path, const char* alias, const char* device_id,
               const char* keystore_dir) {
    auto db = load_trust_db(path);
    if (!db) return 1;
    const std::string id = device_id != nullptr ? std::string{device_id}
                                                : generate_device_id(alias);
    auto created = db->create_identity(id, alias);
    if (!created) {
        std::fprintf(stderr, "trust-init failed: %s\n", created.error().message.c_str());
        return 1;
    }
    if (keystore_dir != nullptr) {
        // ADR-017：将平台原生 TLS 身份的真实证书指纹与 SPKI 摘要写入 trust.db。
        auto backend = aster::sync::platform::make_tls_backend(keystore_dir);
        aster::sync::platform::TlsIdentity identity;
        std::string error;
        if (!backend->ensure_identity(id, alias, &identity, &error)) {
            std::fprintf(stderr, "trust-init: TLS identity failed: %s\n", error.c_str());
            return 1;
        }
        auto bound = db->bind_tls_identity(identity.fingerprint, identity.public_key_hash,
                                           identity.alias);
        if (!bound) {
            std::fprintf(stderr, "trust-init: bind TLS identity failed: %s\n",
                         bound.error().message.c_str());
            return 1;
        }
        created = bound.value();
    }
    std::printf("trust-init: PASS (%s)\n", path);
    std::printf("  deviceId    : %s\n", created.value().device_id.c_str());
    std::printf("  alias       : %s\n", created.value().alias.c_str());
    std::printf("  keySource   : %s\n", created.value().key_source.c_str());
    std::printf("  fingerprint : %s\n", created.value().fingerprint.c_str());
    std::printf("  keyHash     : %s\n", created.value().key_hash.c_str());
    return 0;
}

int trust_show(const char* path) {
    auto db = load_trust_db(path);
    if (!db) return 1;
    const auto& id = db->identity();
    std::printf("trust-show (%s)\n", path);
    std::printf("  deviceId    : %s\n", id.device_id.c_str());
    std::printf("  alias       : %s\n", id.alias.c_str());
    std::printf("  keySource   : %s\n", id.key_source.c_str());
    std::printf("  fingerprint : %s\n", id.fingerprint.c_str());
    std::printf("  keyHash     : %s\n", id.key_hash.c_str());
    std::size_t active = 0;
    std::size_t revoked = 0;
    for (const auto& e : db->trusted_entries()) {
        if (e.state == aster::sync::TrustState::Active) ++active; else ++revoked;
        std::printf("  %-9s %s pair=%s key=%s scope=",
                    aster::sync::trust_state_name(e.state).data(), e.fingerprint.c_str(),
                    e.pair_id.c_str(), e.pinned_key_hash.substr(0, 16).c_str());
        for (std::size_t i = 0; i < e.sync_scope.size(); ++i) {
            std::printf("%s%s", i == 0 ? "" : ",", e.sync_scope[i].c_str());
        }
        std::printf("\n");
    }
    std::printf("  trusted     : %zu active, %zu revoked\n", active, revoked);
    const auto invitations = db->pending_invitations();
    std::printf("  invitations : %zu pending\n", invitations.size());
    for (const auto& inv : invitations) {
        std::printf("  room=%s peer=%s expiresAtMs=%llu localConfirmed=%d remoteConfirmed=%d pinPassed=%d attempts=%u\n",
                    inv.room_id.c_str(), inv.peer_fingerprint.c_str(),
                    static_cast<unsigned long long>(inv.expires_at_ms),
                    inv.local_confirmed ? 1 : 0, inv.remote_confirmed ? 1 : 0,
                    inv.pin_passed ? 1 : 0, inv.pin_attempts);
    }
    return 0;
}

int trust_invite(const char* path, const char* room, const char* peer_fp,
                 const char* pin, std::int64_t now_ms) {
    auto db = load_trust_db(path);
    if (!db) return 1;
    auto created = db->create_invitation(room, peer_fp, pin,
                                         static_cast<std::uint64_t>(now_ms));
    if (!created) {
        std::fprintf(stderr, "trust-invite failed: %s\n", created.error().message.c_str());
        return 1;
    }
    if (!created.value()) {
        std::fprintf(stderr, "trust-invite: room already active or invalid arguments\n");
        return 1;
    }
    std::printf("trust-invite: PASS (room=%s, peer=%s, ttlMs=%llu)\n", room, peer_fp,
                static_cast<unsigned long long>(aster::sync::kInviteTtlMs));
    std::printf("  pin         : %s (shown once; only its SHA-256 is stored)\n", pin);
    return 0;
}

int trust_pin(const char* path, const char* room, const char* pin, std::int64_t now_ms) {
    auto db = load_trust_db(path);
    if (!db) return 1;
    auto result = db->verify_pin(room, pin, static_cast<std::uint64_t>(now_ms));
    if (!result) {
        std::fprintf(stderr, "trust-pin failed: %s\n", result.error().message.c_str());
        return 1;
    }
    std::printf("trust-pin: PASS (%s: %s)\n", room,
                aster::sync::pin_result_name(result.value()).data());
    return result.value() == aster::sync::PinResult::Ok ? 0 : 1;
}

int trust_confirm(const char* path, const char* room, bool local, std::int64_t now_ms) {
    auto db = load_trust_db(path);
    if (!db) return 1;
    auto result = local ? db->confirm_local(room, static_cast<std::uint64_t>(now_ms))
                        : db->confirm_remote(room, static_cast<std::uint64_t>(now_ms));
    if (!result) {
        std::fprintf(stderr, "trust-confirm failed: %s\n", result.error().message.c_str());
        return 1;
    }
    if (!result.value()) {
        std::fprintf(stderr, "trust-confirm: room unknown, expired or consumed\n");
        return 1;
    }
    std::printf("trust-confirm: PASS (%s, %s)\n", room, local ? "local" : "remote");
    return 0;
}

int trust_activate(const char* path, const char* room, const char* pinned_key_hash,
                   std::int64_t now_ms) {
    auto db = load_trust_db(path);
    if (!db) return 1;
    auto entry = db->activate(room, pinned_key_hash, static_cast<std::uint64_t>(now_ms));
    if (!entry) {
        std::fprintf(stderr, "trust-activate failed: %s\n", entry.error().message.c_str());
        return 1;
    }
    std::printf("trust-activate: PASS (%s -> %s, state=active)\n", room,
                entry.value().fingerprint.c_str());
    std::printf("  pinnedKeyHash : %s\n", entry.value().pinned_key_hash.c_str());
    return 0;
}

int trust_revoke(const char* path, const char* fingerprint) {
    auto db = load_trust_db(path);
    if (!db) return 1;
    auto result = db->revoke(fingerprint);
    if (!result) {
        std::fprintf(stderr, "trust-revoke failed: %s\n", result.error().message.c_str());
        return 1;
    }
    std::printf("trust-revoke: PASS (%s, state=revoked)\n", fingerprint);
    return result.value() ? 0 : 1;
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
    if (cmd == "trust-init") {
        return argc >= 4 ? trust_init(argv[2], argv[3], argc >= 5 ? argv[4] : nullptr,
                                      argc >= 6 ? argv[5] : nullptr)
                         : (print_help(), 2);
    }
    if (cmd == "trust-show") {
        return argc >= 3 ? trust_show(argv[2]) : (print_help(), 2);
    }
    if (cmd == "trust-invite") {
        return argc >= 6 ? trust_invite(argv[2], argv[3], argv[4], argv[5],
                                        parse_now_or_clock(argc, argv, 6))
                         : (print_help(), 2);
    }
    if (cmd == "trust-pin") {
        return argc >= 5 ? trust_pin(argv[2], argv[3], argv[4],
                                     parse_now_or_clock(argc, argv, 5))
                         : (print_help(), 2);
    }
    if (cmd == "trust-confirm") {
        if (argc < 5 || (std::string_view{argv[4]} != "local" &&
                         std::string_view{argv[4]} != "remote")) {
            print_help();
            return 2;
        }
        return trust_confirm(argv[2], argv[3], std::string_view{argv[4]} == "local",
                             parse_now_or_clock(argc, argv, 5));
    }
    if (cmd == "trust-activate") {
        return argc >= 5 ? trust_activate(argv[2], argv[3], argv[4],
                                          parse_now_or_clock(argc, argv, 5))
                         : (print_help(), 2);
    }
    if (cmd == "trust-revoke") {
        return argc >= 4 ? trust_revoke(argv[2], argv[3]) : (print_help(), 2);
    }
    if (cmd == "session-check") return session_check();
    if (cmd == "http-check") return http_check();
    if (cmd == "lan-check") return lan_check();
    if (cmd == "lan-interfaces") return lan_interfaces();
    if (cmd == "lan-discover") return lan_discover(argc, argv);
    if (cmd == "lan-register") {
        return argc >= 4 ? lan_register(argv[2], argv[3],
                                        argc >= 5 ? argv[4] : "fp-lan-client")
                         : (print_help(), 2);
    }
    if (cmd == "lan-guide") return lan_guide();
    if (cmd == "lan-announce") return lan_announce(argc, argv);
    if (cmd == "lan-listen") return lan_listen(argc, argv);
    if (cmd == "lan-serve") return lan_serve(argc, argv);
    if (cmd == "lan-serve-tls") return lan_serve_tls(argc, argv);
    if (cmd == "lan-send-tls") return lan_send_tls(argc, argv);
    if (cmd == "tls-contract") return tls_contract();
    if (cmd == "tls-identity") return tls_identity(argc, argv);
    if (cmd == "oob-contract") return oob_contract();
    if (cmd == "bt-oob-info") return bt_oob_info();
    if (cmd == "oob-check") {
        return argc >= 4 ? oob_check(argv[2], argv[3]) : (print_help(), 2);
    }
    if (cmd == "bt-oob-serve" || cmd == "bt-oob-connect") {
        return bt_oob_run(argc, argv, cmd == "bt-oob-serve");
    }
    if (cmd == "lan-send") {
        return argc >= 4 ? lan_send(argv[2], argv[3], argc >= 5 ? argv[4] : nullptr,
                                    argc >= 6 ? static_cast<std::size_t>(
                                                    std::strtoull(argv[5], nullptr, 10)) : 0U)
                         : (print_help(), 2);
    }
    if (cmd == "lan-repack") {
        return argc >= 4 ? lan_repack(argv[2], argv[3]) : (print_help(), 2);
    }
    if (cmd == "bundle-create") {
        return argc >= 4 ? bundle_create(argv[2], argv[3],
                                          argc >= 5 ? argv[4] : "local",
                                          argc >= 6 ? std::string_view{argv[5]}
                                                    : std::string_view{"local:1"})
                         : (print_help(), 2);
    }
    if (cmd == "bundle-inspect") {
        return argc >= 3 ? bundle_inspect(argv[2]) : (print_help(), 2);
    }
    if (cmd == "bundle-apply") {
        return argc >= 4 ? bundle_apply(argv[2], argv[3]) : (print_help(), 2);
    }
    if (cmd == "bundle-diff") {
        return argc >= 4 ? bundle_diff(argv[2], argv[3]) : (print_help(), 2);
    }
    if (cmd == "library-apply") {
        return argc >= 5 ? library_apply(argv[2], argv[3], argv[4], parse_now_or_clock(argc, argv, 5))
                         : (print_help(), 2);
    }
    if (cmd == "library-state") {
        return argc >= 3 ? library_state(argv[2]) : (print_help(), 2);
    }
    if (cmd == "library-delete") {
        return argc >= 4 ? library_delete(argv[2], argv[3], parse_now_or_clock(argc, argv, 4))
                         : (print_help(), 2);
    }
    if (cmd == "prefs-set") {
        if (argc < 6) {
            print_help();
            return 2;
        }
        auto scope = aster::sync::PrefScope::User;
        if (argc >= 8) {
            if (std::string_view{argv[7]} == "device") {
                scope = aster::sync::PrefScope::Device;
            } else if (std::string_view{argv[7]} != "user") {
                print_help();
                return 2;
            }
        }
        return prefs_set(argv[2], argv[3], argv[4], argv[5],
                         parse_now_or_clock(argc, argv, 6), false, scope);
    }
    if (cmd == "prefs-remove") {
        return argc >= 5 ? prefs_set(argv[2], argv[3], argv[4], "", parse_now_or_clock(argc, argv, 5), true)
                         : (print_help(), 2);
    }
    if (cmd == "prefs-show") {
        return argc >= 3 ? prefs_show(argv[2]) : (print_help(), 2);
    }
    if (cmd == "prefs-export") {
        return argc >= 4 ? prefs_export(argv[2], argv[3]) : (print_help(), 2);
    }
    if (cmd == "prefs-import") {
        return argc >= 4 ? prefs_import(argv[2], argv[3], parse_now_or_clock(argc, argv, 4))
                         : (print_help(), 2);
    }
    if (cmd == "prefs-rollback") {
        return argc >= 4 ? prefs_rollback(argv[2], std::strtoll(argv[3], nullptr, 10),
                                          parse_now_or_clock(argc, argv, 4))
                         : (print_help(), 2);
    }
    if (cmd == "prefs-sync-tls") return prefs_sync_tls(argc, argv);
    print_help();
    return cmd == "--help" ? 0 : 2;
}
