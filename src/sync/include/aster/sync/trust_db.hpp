#pragma once

#include <aster/base/export.hpp>
#include <aster/base/result.hpp>
#include <aster/sync/identity.hpp>

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace aster::sync {

/// 本机设备身份。`key_source` 为 `placeholder`（S1 占位承诺）或 `tls-spki`
/// （ADR-017 真实 ECDSA 证书 DER SHA-256 指纹 + SPKI SHA-256 公钥摘要）。
struct LocalIdentity {
    std::string device_id;
    std::string alias;
    std::string fingerprint;
    std::string key_hash;
    std::string key_source{"placeholder"};
};

/// 持久化设备身份与信任台账（`trust.db`，确定性 JSON + 原子替换）。
///
/// - 邀请只保存 PIN / PSK 的 SHA-256 摘要，不保存明文口令；
/// - nonce LRU 是易失的，仅驻留内存，重启不会重放旧会话；
/// - 配对状态（已钉扎的对端公钥、撤销记录、未完成的邀请）跨进程重启保留，
///   满足 S4「等待热点期间配对状态不丢失」的退出条件。
class ASTER_API TrustDatabase {
public:
    explicit TrustDatabase(std::string path);

    const std::string& path() const noexcept { return path_; }
    const LocalIdentity& identity() const noexcept { return identity_; }
    TrustStore& store() noexcept { return store_; }
    const TrustStore& store() const noexcept { return store_; }

    /// 读取数据库；文件不存在时为空库，损坏时返回 CorruptData
    base::Result<void> load();

    /// 确定性写出（临时文件 + 原子替换）
    base::Result<void> save() const;

    /// 创建本机身份；已有不同 device_id 时返回 Conflict，同一设备可更新别名
    base::Result<LocalIdentity> create_identity(std::string device_id, std::string alias);
    bool has_identity() const noexcept { return !identity_.device_id.empty(); }
    bool is_tls_bound() const noexcept { return identity_.key_source == "tls-spki"; }

    /// ADR-017：把平台原生 TLS 身份的真实证书指纹与 SPKI SHA-256 公钥摘要绑定到台账。
    /// 同一身份重复绑定幂等；与已绑定摘要不一致时返回 AlreadyExists（防止身份漂移）。
    base::Result<LocalIdentity> bind_tls_identity(std::string_view fingerprint,
                                                  std::string_view public_key_hash,
                                                  std::string_view alias = {});

    /// ADR-017：记录 TOFU 首次接触的对端身份与公钥固定，跨进程重启持续生效。
    /// 已知公钥再次出现时幂等；更换密钥或已撤销条目一律拒绝，不覆盖历史信任。
    base::Result<TrustEntry> record_tofu_peer(std::string_view fingerprint,
                                              std::string_view pinned_key_hash,
                                              std::uint64_t now_ms);

    base::Result<bool> create_invitation(std::string room_id, std::string peer_fingerprint,
                                         std::string pin, std::uint64_t now_ms);
    base::Result<PinResult> verify_pin(std::string_view room_id, std::string_view pin,
                                       std::uint64_t now_ms);
    base::Result<bool> confirm_local(std::string_view room_id, std::uint64_t now_ms);
    base::Result<bool> confirm_remote(std::string_view room_id, std::uint64_t now_ms);
    base::Result<TrustEntry> activate(std::string_view room_id, std::string_view pinned_key_hash,
                                      std::uint64_t now_ms);
    base::Result<bool> revoke(std::string_view fingerprint);

    KeyCheck verify_key(std::string_view fingerprint,
                        std::string_view presented_key_hash) const noexcept;
    bool is_active(std::string_view fingerprint) const noexcept;
    std::vector<TrustEntry> trusted_entries() const;
    std::vector<Invitation> pending_invitations() const;
    /// 供 mTLS 握手构造 TlsPeerPolicy：已钉扎与已撤销的公钥摘要集合。
    std::vector<std::string> trusted_pins() const;
    std::vector<std::string> revoked_pins() const;
    std::size_t purge_expired(std::uint64_t now_ms);

private:
    std::string path_;
    LocalIdentity identity_;
    TrustStore store_;
};

} // namespace aster::sync
