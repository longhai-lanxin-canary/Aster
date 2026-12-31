#include "lan_server.hpp"

#include "lan_socket.hpp"
#include "platform_tls.hpp"

#include <aster/base/sha256.hpp>
#include <aster/format/opc_package.hpp>
#include <aster/sync/bundle.hpp>
#include <aster/sync/json.hpp>
#include <aster/sync/protocol.hpp>
#include <aster/sync/trust_db.hpp>

#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <utility>

namespace aster::sync::lan {
namespace {

bool valid_hash(std::string_view hash) noexcept {
    if (hash.size() != 64u) return false;
    for (const char c : hash) {
        if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) return false;
    }
    return true;
}

HttpResponse json_ok(std::string body) {
    HttpResponse resp;
    resp.body = std::move(body);
    return resp;
}

std::string deterministic_session_id(const PrepareSyncRequest& req) {
    std::string seed = req.sender_fingerprint;
    for (const auto& hash : req.missing_hashes) {
        seed.push_back('|');
        seed.append(hash);
    }
    return base::sha256(seed).hex().substr(0, 16);
}

std::int64_t system_clock_ms() {
    return static_cast<std::int64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::system_clock::now().time_since_epoch()).count());
}

aster::base::ByteBuffer read_bytes(const std::filesystem::path& path) {
    using aster::base::ByteBuffer;
    std::ifstream in{path, std::ios::binary};
    if (!in) return {};
    const std::string text{std::istreambuf_iterator<char>{in},
                           std::istreambuf_iterator<char>{}};
    if (!in.eof() && !in.good()) return {};
    ByteBuffer bytes;
    bytes.reserve(text.size());
    for (const char c : text) {
        bytes.push_back(static_cast<std::byte>(static_cast<unsigned char>(c)));
    }
    return bytes;
}

const char* library_action_name(LibraryAction action) noexcept {
    switch (action) {
        case LibraryAction::AdoptRemote: return "adopt-remote";
        case LibraryAction::KeepLocal: return "keep-local";
        case LibraryAction::ConflictCopy: return "conflict-copy";
        case LibraryAction::NoChange: return "no-change";
    }
    return "unknown";
}

} // namespace

LanSyncServer::LanSyncServer(std::string alias, std::string fingerprint, std::string out_dir)
    : alias_(std::move(alias)), fingerprint_(std::move(fingerprint)), out_dir_(std::move(out_dir)) {}

void LanSyncServer::set_prefs_sync(PrefsSyncExchange* prefs_sync, std::int64_t now_ms) noexcept {
    prefs_sync_ = prefs_sync;
    prefs_now_ms_ = now_ms;
}

void LanSyncServer::set_library(SyncLibrary* library, std::string doc_name,
                                std::int64_t now_ms) noexcept {
    library_ = library;
    doc_name_ = std::move(doc_name);
    library_now_ms_ = now_ms;
}

HttpResponse LanSyncServer::handle(const HttpRequest& request) {
    ++stats_.requests;
    switch (match_route(request)) {
        case ApiRoute::Info:
            if (request.method != HttpMethod::Get) break;
            return json_ok(InfoResponse{alias_, fingerprint_}.encode());
        case ApiRoute::PrepareSync:
            if (request.method != HttpMethod::Post) break;
            return on_prepare(request);
        case ApiRoute::Chunk:
            if (request.method != HttpMethod::Post) break;
            return on_chunk(request);
        case ApiRoute::Cancel:
            if (request.method != HttpMethod::Post) break;
            stop_ = true;
            stats_.cancelled = session_.cancel();
            return json_ok("{\"cancelled\":true}");
        case ApiRoute::Register:
            if (request.method != HttpMethod::Post) break;
            return on_register(request);
        case ApiRoute::PrefsSync:
            return on_prefs_sync(request);
        case ApiRoute::Unknown:
            return make_error(404, "Not Found", "unknown route");
    }
    return make_error(400, "Bad Request", "method not allowed for route");
}

HttpResponse LanSyncServer::on_register(const HttpRequest& request) {
    // 发现阶段只登记元数据（别名 / 指纹占位 / 端口），不授予任何信任；
    // 真正的配对与证书固定仍由 S1（mTLS + TOFU + PIN / 蓝牙 OOB）负责。
    const auto info = DeviceInfo::decode(request.body);
    if (!info) {
        ++stats_.rejected;
        return make_error(400, "Bad Request", "invalid register request");
    }
    bool known = false;
    for (const auto& peer : peers_) {
        if (peer.alias == info->alias && peer.fingerprint == info->fingerprint) {
            known = true;
            break;
        }
    }
    if (!known) {
        DiscoveredPeer peer;
        peer.alias = info->alias;
        peer.fingerprint = info->fingerprint;
        peer.port = info->port;
        peers_.push_back(std::move(peer));
    }
    ++stats_.registered;
    return json_ok(InfoResponse{alias_, fingerprint_}.encode());
}

HttpResponse LanSyncServer::on_prefs_sync(const HttpRequest& request) {
    if (prefs_sync_ == nullptr) {
        ++stats_.rejected;
        return make_error(503, "Service Unavailable", "prefs sync not configured");
    }
    const std::int64_t now_ms = prefs_now_ms_ > 0 ? prefs_now_ms_ : system_clock_ms();
    const HttpResponse response = prefs_sync_->handle(request, now_ms);
    if (response.status == 200) {
        stats_.prefs_synced = true;
        stats_.prefs_applied = prefs_sync_->applied();
        std::printf("lan-serve: prefs-sync applied %zu field(s) (user scope only)\n",
                    stats_.prefs_applied);
        std::fflush(stdout);
    } else {
        ++stats_.rejected;
    }
    return response;
}

HttpResponse LanSyncServer::on_prepare(const HttpRequest& request) {
    const auto decoded = PrepareSyncRequest::decode(request.body);
    if (!decoded) {
        ++stats_.rejected;
        return make_error(400, "Bad Request", "invalid prepare-sync request");
    }
    const std::string id = deterministic_session_id(*decoded);
    const bool resume = session_.has_active() && session_.session_id() == id;
    const SessionError state = session_.prepare(id, decoded->missing_hashes);
    if (state != SessionError::Ok) {
        ++stats_.rejected;
        return make_error(session_error_status(state), "Conflict", "single active session");
    }
    if (!resume) {
        manifest_hash_ = decoded->missing_hashes.empty() ? std::string{} : decoded->missing_hashes.front();
        stats_.completed = false;
    }
    session_id_ = id;
    // 首次 prepare 授权全部块；幂等重试（断连续传）只授权仍缺失的块。
    // 复用 PrepareSyncResponse 现有字段，不改动 U1 线协议与 protocol-vector。
    const std::vector<std::string> granted = resume ? session_.missing() : session_.tickets();
    PrepareSyncResponse resp;
    resp.session_id = id;
    for (const auto& hash : granted) {
        resp.granted_hashes.push_back(hash);
        resp.tokens.push_back(chunk_token(id, hash));
    }
    if (resp.granted_hashes.empty()) {
        stats_.completed = write_received_manifest();
    }
    return json_ok(resp.encode());
}

HttpResponse LanSyncServer::on_chunk(const HttpRequest& request) {
    const std::string_view hash = query_param(request.query, "hash");
    const std::string_view token = query_param(request.query, "token");
    const std::string_view session = query_param(request.query, "session");
    if (!valid_hash(hash) || token.empty() || session != session_id_) {
        ++stats_.rejected;
        return make_error(401, "Unauthorized", "invalid chunk ticket");
    }
    const std::string digest = base::sha256(request.body).hex();
    const SessionError state = session_.receive_chunk(hash, token, digest);
    if (state != SessionError::Ok) {
        ++stats_.rejected;
        return make_error(session_error_status(state), "Unprocessable Entity",
                          "chunk rejected by session state machine");
    }
    const bool is_manifest = !manifest_hash_.empty() && hash == manifest_hash_;
    if (!store_chunk(hash, request.body, is_manifest)) {
        ++stats_.rejected;
        return make_error(500, "Internal Server Error", "cannot store chunk");
    }
    if (!is_manifest) {
        ++stats_.chunks;
        stats_.bytes += request.body.size();
    }
    if (session_.missing().empty()) {
        stats_.completed = write_received_manifest();
    }
    return json_ok("{\"received\":true}");
}

bool LanSyncServer::store_chunk(std::string_view hash, std::string_view bytes, bool manifest) {
    std::error_code ec;
    const std::filesystem::path dir = std::filesystem::path{out_dir_} / (manifest ? "" : "chunks");
    std::filesystem::create_directories(dir, ec);
    if (ec) return false;
    const std::string name = manifest ? "manifest.json" : std::string{hash};
    const std::filesystem::path final_path = dir / name;
    const std::filesystem::path tmp_path = dir / (name + ".tmp");
    {
        std::ofstream out{tmp_path, std::ios::binary | std::ios::trunc};
        if (!out) return false;
        out.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
        if (!out.good()) return false;
    }
    if (std::rename(tmp_path.string().c_str(), final_path.string().c_str()) != 0) {
        std::error_code ignored;
        std::filesystem::remove(tmp_path, ignored);
        return false;
    }
    return true;
}

bool LanSyncServer::write_received_manifest() {
    std::error_code ec;
    std::filesystem::create_directories(out_dir_, ec);
    if (ec) return false;
    Json chunks = Json::array_value();
    for (const auto& hash : session_.tickets()) {
        if (hash != manifest_hash_) chunks.push(Json::string_value(hash));
    }
    Json root = Json::object_value();
    root.set("bytes", Json::int_value(static_cast<std::int64_t>(stats_.bytes)));
    root.set("chunks", std::move(chunks));
    root.set("manifestHash", Json::string_value(manifest_hash_));
    root.set("sessionId", Json::string_value(session_id_));
    const std::filesystem::path path = std::filesystem::path{out_dir_} / "received.json";
    std::ofstream out{path, std::ios::binary | std::ios::trunc};
    if (!out) return false;
    const std::string body = root.encode();
    out.write(body.data(), static_cast<std::streamsize>(body.size()));
    out.flush();
    if (!out.good()) return false;
    out.close();
    return finalize_library();
}

bool LanSyncServer::finalize_library() {
    if (library_ == nullptr) return true;
    using aster::base::ByteView;
    using namespace aster::sync;
    const std::filesystem::path root{out_dir_};
    auto manifest_bytes = read_bytes(root / "manifest.json");
    if (manifest_bytes.empty()) return false;

    format::OpcPackage package;
    format::OpcPart mf;
    mf.name = std::string{kBundleManifestName};
    mf.bytes = std::move(manifest_bytes);
    if (!package.add_part(std::move(mf))) return false;

    std::error_code ec;
    const std::filesystem::path chunk_dir = root / "chunks";
    for (const auto& entry : std::filesystem::directory_iterator(chunk_dir, ec)) {
        if (ec || !entry.is_regular_file()) continue;
        const std::string hash = entry.path().filename().string();
        if (!valid_hash(hash)) continue;
        auto bytes = read_bytes(entry.path());
        if (bytes.empty()) return false;
        format::OpcPart part;
        part.name = std::string{kBundleChunkPrefix} + hash;
        part.bytes = std::move(bytes);
        if (!package.add_part(std::move(part))) return false;
    }
    if (ec) return false;

    const auto packed = format::default_opc_container().pack(package);
    if (!packed) return false;
    const auto view = read_bundle(ByteView{packed.value().data(), packed.value().size()});
    if (!view) {
        std::fprintf(stderr, "lan-serve-tls: reassembled bundle rejected (%s)\n",
                     view.error().message.c_str());
        return false;
    }
    const std::int64_t now_ms = library_now_ms_ > 0 ? library_now_ms_ : system_clock_ms();
    auto outcome = library_->apply_bundle(view.value(), doc_name_, now_ms);
    if (!outcome) {
        std::fprintf(stderr, "lan-serve-tls: library apply failed (%s)\n",
                     outcome.error().message.c_str());
        return false;
    }
    ++stats_.library_applied;
    std::printf("lan-serve-tls: library action=%s file=%s sha256=%.16s conflict=%s\n",
                library_action_name(outcome.value().action),
                outcome.value().file_name.c_str(),
                outcome.value().sha256.c_str(),
                outcome.value().conflict_name.c_str());
    std::fflush(stdout);
    return true;
}

int LanSyncServer::serve(std::string_view bind_ip, std::uint16_t port,
                         std::size_t max_requests) {
    if (!init_stack()) {
        std::fprintf(stderr, "lan-serve: socket stack unavailable\n");
        return 1;
    }
    const Destination bind = make_ipv4(bind_ip, port);
    std::string error;
    Socket listener = listen_local(bind, &error);
    if (!listener.valid()) {
        std::fprintf(stderr, "lan-serve: %s\n", error.c_str());
        shutdown_stack();
        return 1;
    }
    std::printf("lan-serve: listening on %.*s:%u (max %zu requests)\n",
                static_cast<int>(bind_ip.size()), bind_ip.data(), static_cast<unsigned>(port),
                max_requests);
    std::fflush(stdout);   // 就绪信号必须立即可见，便于对端/测试及时连接
    int rc = 0;
    while (!stop_ && max_requests > 0) {
        --max_requests;
        Destination peer{};
        Socket connection = accept_local(listener, &peer, &error);
        if (!connection.valid()) {
            if (!error.empty()) {
                std::fprintf(stderr, "lan-serve: %s\n", error.c_str());
                ++stats_.rejected;
            }
            continue;   // bounded: max_requests counts every accept attempt
        }
        const std::string raw = receive_http(connection, &error);
        if (raw.empty()) {
            std::fprintf(stderr, "lan-serve: %s\n", error.c_str());
            continue;
        }
        const auto request = parse_http_request(raw);
        const HttpResponse response = request ? handle(*request)
                                              : make_error(400, "Bad Request", "malformed HTTP");
        if (!request) ++stats_.rejected;
        if (!send_all(connection, response.serialize(), &error)) {
            std::fprintf(stderr, "lan-serve: %s\n", error.c_str());
            rc = 1;
        }
    }
    shutdown_stack();
    std::printf("lan-serve: PASS (%zu requests, %zu chunks, %zu bytes, %zu rejected, "
                "%zu registered, %zu library applied)\n",
                stats_.requests, stats_.chunks, stats_.bytes, stats_.rejected, stats_.registered,
                stats_.library_applied);
    if (!stats_.completed && !stats_.prefs_synced) {
        std::fprintf(stderr, "lan-serve: session did not complete\n");
        return 1;
    }
    return rc;
}

int LanSyncServer::serve_tls(std::string_view bind_ip, std::uint16_t port,
                             std::size_t max_requests, platform::ITlsBackend* tls,
                             const TlsPeerPolicy& policy, TrustDatabase* trust_db) {
    if (tls == nullptr) {
        std::fprintf(stderr, "lan-serve-tls: TLS backend unavailable\n");
        return 1;
    }
    if (!init_stack()) {
        std::fprintf(stderr, "lan-serve-tls: socket stack unavailable\n");
        return 1;
    }
    const Destination bind = make_ipv4(bind_ip, port);
    std::string error;
    Socket listener = listen_local(bind, &error);
    if (!listener.valid()) {
        std::fprintf(stderr, "lan-serve-tls: %s\n", error.c_str());
        shutdown_stack();
        return 1;
    }
    std::printf("lan-serve-tls: listening on %.*s:%u (TLS 1.3 mTLS, max %zu requests)\n",
                static_cast<int>(bind_ip.size()), bind_ip.data(), static_cast<unsigned>(port),
                max_requests);
    std::fflush(stdout);   // 就绪信号必须立即可见，避免等待方撞上 accept 超时
    int rc = 0;
    while (!stop_ && max_requests > 0) {
        --max_requests;
        Destination peer{};
        Socket connection = accept_local(listener, &peer, &error);
        if (!connection.valid()) {
            if (!error.empty()) {
                std::fprintf(stderr, "lan-serve-tls: %s\n", error.c_str());
                ++stats_.rejected;
            }
            continue;
        }
        error.clear();
        TlsPeerPolicy effective = policy;
        if (trust_db != nullptr) {
            effective.trusted_pins = trust_db->trusted_pins();
            effective.revoked_pins = trust_db->revoked_pins();
            effective.allow_first_contact = true;
        }
        platform::TlsIdentity identity;
        auto channel = tls->server_handshake(connection, effective, &identity, &error);
        if (!channel) {
            ++stats_.rejected;
            std::fprintf(stderr, "lan-serve-tls: handshake rejected (%s)\n", error.c_str());
            continue;
        }
        ++stats_.tls_peers;
        const auto verdict = channel->verdict();
        std::printf("lan-serve-tls: peer %s pin=%s (%s)\n", identity.device_id.c_str(),
                    identity.public_key_hash.c_str(),
                    std::string{tls_verdict_name(verdict)}.c_str());
        if (trust_db != nullptr && verdict == TlsVerdict::FirstContact) {
            auto recorded = trust_db->record_tofu_peer(identity.fingerprint,
                                                       identity.public_key_hash, 0u);
            if (!recorded) {
                ++stats_.rejected;
                std::fprintf(stderr, "lan-serve-tls: cannot persist TOFU peer (%s)\n",
                             recorded.error().message.c_str());
                continue;
            }
            std::printf("lan-serve-tls: persisted TOFU pin %s (%s)\n",
                        identity.public_key_hash.c_str(), recorded.value().pair_id.c_str());
        }
        const std::string raw = channel->read_all(&error);
        if (raw.empty()) {
            std::fprintf(stderr, "lan-serve-tls: %s\n", error.c_str());
            ++stats_.rejected;
            continue;
        }
        const auto request = parse_http_request(raw);
        const HttpResponse response = request ? handle(*request)
                                              : make_error(400, "Bad Request", "malformed HTTP");
        if (!request) ++stats_.rejected;
        if (!channel->write_all(response.serialize(), &error)) {
            std::fprintf(stderr, "lan-serve-tls: %s\n", error.c_str());
            rc = 1;
        }
    }
    shutdown_stack();
    std::printf("lan-serve-tls: PASS (%zu requests, %zu chunks, %zu bytes, %zu rejected, "
                "%zu tls peers, %zu prefs applied, %zu library applied)\n",
                stats_.requests, stats_.chunks, stats_.bytes, stats_.rejected, stats_.tls_peers,
                stats_.prefs_applied, stats_.library_applied);
    if (!stats_.completed && !stats_.prefs_synced) {
        std::fprintf(stderr, "lan-serve-tls: session did not complete\n");
        return 1;
    }
    return rc;
}

} // namespace aster::sync::lan
