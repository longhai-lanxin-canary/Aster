#pragma once

// S3 receiver: real socket loop plus the REST route handler that drives SyncSession.
// handle() is pure logic (no socket), so the protocol stays testable on all three desktops.

#include <aster/sync/http_message.hpp>
#include <aster/sync/library_sync.hpp>
#include <aster/sync/prefs_sync.hpp>
#include <aster/sync/session.hpp>
#include <aster/sync/tls_policy.hpp>

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace aster::sync {
class TrustDatabase;
namespace platform {
class ITlsBackend;
}
}

namespace aster::sync::lan {

struct LanServerStats {
    std::size_t requests{0};
    std::size_t chunks{0};
    std::size_t bytes{0};
    std::size_t rejected{0};
    std::size_t registered{0};
    std::size_t tls_peers{0};
    std::size_t prefs_applied{0};
    std::size_t library_applied{0};
    bool prefs_synced{false};
    bool completed{false};
    bool cancelled{false};
};

/// 发现阶段通过 POST /register 上报的远端设备元数据（仅元数据，信任仍由 S1 证书/PIN 建立）。
struct DiscoveredPeer {
    std::string alias;
    std::string fingerprint;
    std::uint16_t port{0};
};

class LanSyncServer {
public:
    LanSyncServer(std::string alias, std::string fingerprint, std::string out_dir);

    HttpResponse handle(const HttpRequest& request);
    int serve(std::string_view bind_ip, std::uint16_t port, std::size_t max_requests);
    /// ADR-017：TLS 1.3 双向认证接收端。同一套路由与状态机，无明文回退。
    /// trust_db 非空时每次握手前刷新已钉扎/已撤销公钥集合，并在首次接触后持久化 TOFU 结果。
    int serve_tls(std::string_view bind_ip, std::uint16_t port, std::size_t max_requests,
                  platform::ITlsBackend* tls, const TlsPeerPolicy& policy,
                  TrustDatabase* trust_db = nullptr);

    /// 挂载偏好同步处理器（ADR-016）；now_ms == 0 时取系统时钟。
    void set_prefs_sync(PrefsSyncExchange* prefs_sync, std::int64_t now_ms = 0) noexcept;

    /// 挂载接收端同步库（S5）：每个完成的 CAS 会话在保真门禁后自动入库或生成冲突副本。
    void set_library(SyncLibrary* library, std::string doc_name,
                     std::int64_t now_ms = 0) noexcept;

    const LanServerStats& stats() const noexcept { return stats_; }
    const std::vector<DiscoveredPeer>& peers() const noexcept { return peers_; }
    bool stop_requested() const noexcept { return stop_; }

private:
    HttpResponse on_register(const HttpRequest& request);
    HttpResponse on_prefs_sync(const HttpRequest& request);
    HttpResponse on_prepare(const HttpRequest& request);
    HttpResponse on_chunk(const HttpRequest& request);
    bool store_chunk(std::string_view hash, std::string_view bytes, bool manifest);
    bool write_received_manifest();
    bool finalize_library();

    std::string alias_;
    std::string fingerprint_;
    std::string out_dir_;
    std::string session_id_;
    std::string manifest_hash_;
    SyncSession session_;
    std::vector<DiscoveredPeer> peers_;
    LanServerStats stats_;
    PrefsSyncExchange* prefs_sync_{nullptr};
    std::int64_t prefs_now_ms_{0};
    SyncLibrary* library_{nullptr};
    std::string doc_name_;
    std::int64_t library_now_ms_{0};
    bool stop_{false};
};

} // namespace aster::sync::lan
