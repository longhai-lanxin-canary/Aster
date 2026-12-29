#pragma once

#include <aster/base/export.hpp>

#include <cstddef>
#include <cstdint>
#include <deque>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace aster::sync {

/// LocalSend 风格信任模型参数（S1 纯数据层，不生成密钥、不创建 socket）
inline constexpr std::uint64_t kInviteTtlMs = 120u * 1000u;
inline constexpr std::uint32_t kPinMaxAttempts = 3u;
inline constexpr std::size_t kNonceCacheSize = 200u;

enum class TrustState { Unknown, Pending, Active, Revoked };

inline constexpr std::string_view trust_state_name(TrustState s) noexcept {
    switch (s) {
        case TrustState::Unknown: return "unknown";
        case TrustState::Pending: return "pending";
        case TrustState::Active: return "active";
        case TrustState::Revoked: return "revoked";
    }
    return "unknown";
}

struct TrustEntry {
    std::string fingerprint;      ///< 证书公钥 SHA-256 十六进制，作为 Device ID
    std::string pinned_key_hash;  ///< TOFU 钉住的公钥摘要
    std::string pair_id;
    TrustState state{TrustState::Unknown};
    std::vector<std::string> sync_scope;
};

enum class PinResult {
    Ok,
    WrongPin,
    Expired,
    Consumed,
    UnknownInvite,
    TooManyAttempts,
};

inline constexpr std::string_view pin_result_name(PinResult r) noexcept {
    switch (r) {
        case PinResult::Ok: return "ok";
        case PinResult::WrongPin: return "wrong-pin";
        case PinResult::Expired: return "expired";
        case PinResult::Consumed: return "consumed";
        case PinResult::UnknownInvite: return "unknown-invite";
        case PinResult::TooManyAttempts: return "too-many-attempts";
    }
    return "unknown";
}

enum class KeyCheck { Match, FirstContact, Mismatch, Revoked };

/// 一次性邀请：短 TTL、双方确认、原子消费；pending 掉线不得自动升级。
/// 只保存 PIN / PSK 的 SHA-256 摘要（可安全持久化），绝不保存明文口令。
struct Invitation {
    std::string room_id;
    std::string psk_hash;
    std::string peer_fingerprint;
    std::string pin_hash;
    std::uint64_t expires_at_ms{0};
    bool local_confirmed{false};
    bool remote_confirmed{false};
    bool pin_passed{false};
    bool consumed{false};
    std::uint32_t pin_attempts{0};
};

/// 设备信任台账：TOFU 公钥钉扎、PIN、双向确认、撤销、nonce LRU 防重放。
/// 所有时间参数由调用方传入单调时钟（now_ms），不含平台时钟调用，保证三平台确定性。
class ASTER_API TrustStore {
public:
    bool create_invitation(std::string room_id, std::string psk,
                           std::string peer_fingerprint, std::string pin,
                           std::uint64_t now_ms);
    PinResult verify_pin(std::string_view room_id, std::string_view pin,
                         std::uint64_t now_ms) noexcept;
    bool confirm_local(std::string_view room_id, std::uint64_t now_ms) noexcept;
    bool confirm_remote(std::string_view room_id, std::uint64_t now_ms) noexcept;

    /// 仅在 PIN 通过 + 双方确认 + 未过期未消费时升级为 Active，返回新钉扎的条目
    std::optional<TrustEntry> activate(std::string_view room_id,
                                       std::string_view pinned_key_hash,
                                       std::uint64_t now_ms);

    /// 已绑定设备重连时校验证书公钥：不同则 Mismatch，撤销则 Revoked
    KeyCheck verify_key(std::string_view fingerprint,
                        std::string_view presented_key_hash) const noexcept;

    /// 记录 TOFU 对端条目；已撤销或已钉扎不同公钥时拒绝，不覆盖历史信任。
    bool trust_peer(TrustEntry entry);

    bool revoke(std::string_view fingerprint) noexcept;
    bool is_active(std::string_view fingerprint) const noexcept;
    std::optional<TrustEntry> entry(std::string_view fingerprint) const;

    /// true = 首次见到该 nonce；false = 重放（LocalSend nonce LRU 模型）
    bool consume_nonce(std::string_view nonce) noexcept;

    /// 状态导出 / 恢复（供 trust.db 持久化；nonce LRU 是易失的，不导出）
    std::vector<Invitation> invitations() const;
    std::vector<TrustEntry> trusted_entries() const;
    bool restore(std::vector<Invitation> invitations, std::vector<TrustEntry> trusted);

    std::size_t invitation_count() const noexcept { return invitations_.size(); }
    std::size_t trusted_count() const noexcept;

private:
    Invitation* find_invitation(std::string_view room_id, std::uint64_t now_ms) noexcept;
    bool expired(const Invitation& inv, std::uint64_t now_ms) const noexcept;

    std::map<std::string, Invitation, std::less<>> invitations_;
    std::map<std::string, TrustEntry, std::less<>> trusted_;
    std::deque<std::string> nonce_order_;
    std::set<std::string, std::less<>> nonce_set_;
};

} // namespace aster::sync
