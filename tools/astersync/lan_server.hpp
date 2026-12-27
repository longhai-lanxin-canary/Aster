#pragma once

// S3 receiver: real socket loop plus the REST route handler that drives SyncSession.
// handle() is pure logic (no socket), so the protocol stays testable on all three desktops.

#include <aster/sync/http_message.hpp>
#include <aster/sync/session.hpp>

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace aster::sync::lan {

struct LanServerStats {
    std::size_t requests{0};
    std::size_t chunks{0};
    std::size_t bytes{0};
    std::size_t rejected{0};
    std::size_t registered{0};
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

    const LanServerStats& stats() const noexcept { return stats_; }
    const std::vector<DiscoveredPeer>& peers() const noexcept { return peers_; }
    bool stop_requested() const noexcept { return stop_; }

private:
    HttpResponse on_register(const HttpRequest& request);
    HttpResponse on_prepare(const HttpRequest& request);
    HttpResponse on_chunk(const HttpRequest& request);
    bool store_chunk(std::string_view hash, std::string_view bytes, bool manifest);
    bool write_received_manifest();

    std::string alias_;
    std::string fingerprint_;
    std::string out_dir_;
    std::string session_id_;
    std::string manifest_hash_;
    SyncSession session_;
    std::vector<DiscoveredPeer> peers_;
    LanServerStats stats_;
    bool stop_{false};
};

} // namespace aster::sync::lan
