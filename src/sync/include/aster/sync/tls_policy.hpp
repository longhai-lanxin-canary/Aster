#pragma once

#include <aster/base/export.hpp>

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

namespace aster::sync {

/// ADR-017 应用层 mTLS 契约（三平台统一，不含平台分支）。
/// 平台原生 TLS 后端（Schannel / Security.framework / 系统 OpenSSL）共用本契约，
/// 由跨平台一致性测试套件验证 U1。
inline constexpr std::string_view kTlsContractVersion = "1.0";
inline constexpr std::string_view kTlsMinVersion = "TLSv1.3";
inline constexpr std::string_view kTlsCertKeyAlgorithm = "ECDSA-P256";
inline constexpr std::string_view kTlsCertSignatureAlgorithm = "ecdsa-with-SHA256";
inline constexpr std::size_t kTlsPinHexLength = 64u;
inline constexpr std::size_t kMaxCertificatePemBytes = 8192u;

enum class TlsVerdict {
    Allow,
    FirstContact,
    PinMismatch,
    InvalidCertificate,
    Revoked,
    HandshakeFailed,
};

inline constexpr std::string_view tls_verdict_name(TlsVerdict verdict) noexcept {
    switch (verdict) {
        case TlsVerdict::Allow: return "allow";
        case TlsVerdict::FirstContact: return "first-contact";
        case TlsVerdict::PinMismatch: return "pin-mismatch";
        case TlsVerdict::InvalidCertificate: return "invalid-certificate";
        case TlsVerdict::Revoked: return "revoked";
        case TlsVerdict::HandshakeFailed: return "handshake-failed";
    }
    return "unknown";
}

/// 对端公钥固定策略：pin 是证书公钥 SPKI 的 SHA-256 十六进制摘要。
/// `expected_pin` 用于严格单点固定；`trusted_pins` / `revoked_pins` 由持久化
/// `trust.db` 提供，使 TOFU 结果与撤销记录跨进程重启持续生效。
/// 判定优先级：无效摘要 > 撤销 > 单点固定 > 已钉扎集合 > 首次接触。
struct TlsPeerPolicy {
    std::string expected_pin;
    std::vector<std::string> trusted_pins;
    std::vector<std::string> revoked_pins;
    bool allow_first_contact{false};
    bool revoked{false};
};

/// 校验证书公钥摘要与钉扎策略（纯函数，三平台后端共用）。
ASTER_API TlsVerdict evaluate_tls_pin(std::string_view observed_pin,
                                      const TlsPeerPolicy& policy) noexcept;

/// 确定性 mTLS 契约向量（JSON + SHA-256），供三平台 CI 比对 U1 一致性。
ASTER_API std::string tls_conformance_vector();

} // namespace aster::sync
