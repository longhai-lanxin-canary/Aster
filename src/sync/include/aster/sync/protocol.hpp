#pragma once

#include <aster/base/export.hpp>

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace aster::sync {

/// 统一线协议常量（U1：三平台完全一致，编码不含平台分支）
inline constexpr std::string_view kProtocolVersion = "1.0";
inline constexpr std::string_view kApiPrefix = "/api/aster/v1";
inline constexpr std::string_view kRouteInfo = "/api/aster/v1/info";
inline constexpr std::string_view kRouteRegister = "/api/aster/v1/register";
inline constexpr std::string_view kRoutePrepareSync = "/api/aster/v1/prepare-sync";
inline constexpr std::string_view kRouteChunk = "/api/aster/v1/chunk";
inline constexpr std::string_view kRouteCancel = "/api/aster/v1/cancel";
inline constexpr std::string_view kRoutePrefsSync = "/api/aster/v1/prefs-sync";
inline constexpr std::string_view kMulticastGroup = "224.0.0.167";
inline constexpr std::uint16_t kDefaultPort = 53317;
inline constexpr std::size_t kChunkSize = 128u * 1024u;
inline constexpr std::size_t kMaxJsonBody = 1024u * 1024u;

enum class TransportKind { LanMtls, BluetoothOob, WifiDirectOptional };

inline constexpr std::string_view transport_kind_name(TransportKind k) noexcept {
    switch (k) {
        case TransportKind::LanMtls: return "lan-mtls";
        case TransportKind::BluetoothOob: return "bluetooth-oob";
        case TransportKind::WifiDirectOptional: return "wifi-direct-optional";
    }
    return "unknown";
}

/// LocalSend 风格的发现 / 注册 DTO
struct DeviceInfo {
    std::string alias;
    std::string version{kProtocolVersion};
    std::string device_type{"desktop"};
    std::string fingerprint;   ///< 证书公钥 SHA-256 十六进制
    std::uint16_t port{kDefaultPort};
    std::string protocol{"https"};
    bool download{false};
    bool announce{true};

    std::string encode() const;
    static std::optional<DeviceInfo> decode(std::string_view text);
};

/// LocalSend 风格 info 响应（发现阶段 GET /info）
struct InfoResponse {
    std::string alias;
    std::string fingerprint;
    std::string version{ kProtocolVersion };
    std::string device_type{"desktop"};
    bool download{false};

    std::string encode() const;
    static std::optional<InfoResponse> decode(std::string_view text);
};

/// prepare-sync：发送方提交部件清单、缺失块哈希、版本向量与可选 PIN
struct PrepareSyncRequest {
    std::string sender_fingerprint;
    std::string pin;
    std::vector<std::string> missing_hashes;
    std::vector<std::pair<std::string, std::uint64_t>> version_vector;
    std::string prefs_payload;   ///< 小型偏好差量（可空）

    std::string encode() const;
    static std::optional<PrepareSyncRequest> decode(std::string_view text);
};

/// prepare-sync 响应：会话 ID 与逐块 token
struct PrepareSyncResponse {
    std::string session_id;
    std::vector<std::string> granted_hashes;
    std::vector<std::string> tokens;   ///< 与 granted_hashes 一一对应

    std::string encode() const;
    static std::optional<PrepareSyncResponse> decode(std::string_view text);
};

enum class SessionState {
    Disabled,
    Discovering,
    Trust,
    Active,
    Reconnecting,
};

inline constexpr std::string_view session_state_name(SessionState s) noexcept {
    switch (s) {
        case SessionState::Disabled: return "disabled";
        case SessionState::Discovering: return "discovering";
        case SessionState::Trust: return "trust";
        case SessionState::Active: return "active";
        case SessionState::Reconnecting: return "reconnecting";
    }
    return "unknown";
}

/// 生成 S0 阶段的确定性协议向量（JSON 编码 + SHA-256），供三平台 CI 比对
ASTER_API std::string protocol_test_vector();

} // namespace aster::sync
