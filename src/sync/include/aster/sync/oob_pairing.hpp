#pragma once

#include <aster/base/export.hpp>

#include <cstddef>
#include <string>
#include <string_view>

namespace aster::sync {

/// ADR-014: Bluetooth Classic RFCOMM is an out-of-band bootstrap channel, never a bulk
/// document transfer channel. The 6-digit numeric comparison binds both peers' real
/// ECDSA SPKI SHA-256 pins to one short-lived session nonce, closing the first-contact
/// TOFU gap. This header is pure CORE data logic: no sockets, no crypto library, no clock.
inline constexpr std::size_t kOobCodeDigits = 6u;
inline constexpr std::size_t kOobNonceHexLength = 32u;
inline constexpr std::size_t kOobMaxFrameBytes = 4096u;
inline constexpr std::string_view kOobFrameMagic = "ASTER-OOB1";
inline constexpr unsigned kRfcommDefaultChannel = 12u;

enum class OobVerdict {
    Match,
    Mismatch,
    Malformed,
    NonceMismatch,
    SameIdentity,
    PinMismatch,
};

inline constexpr std::string_view oob_verdict_name(OobVerdict v) noexcept {
    switch (v) {
        case OobVerdict::Match: return "match";
        case OobVerdict::Mismatch: return "mismatch";
        case OobVerdict::Malformed: return "malformed";
        case OobVerdict::NonceMismatch: return "nonce-mismatch";
        case OobVerdict::SameIdentity: return "same-identity";
        case OobVerdict::PinMismatch: return "pin-mismatch";
    }
    return "malformed";
}

struct OobOffer {
    std::string device_id;
    std::string alias;
    std::string certificate_fingerprint;  ///< 证书 DER 的 SHA-256 十六进制（64 位）
    std::string spki_pin;                  ///< 公钥 SPKI DER 的 SHA-256 十六进制（64 位）
    std::string nonce;                     ///< 本次 OOB 会话的 32 位十六进制随机数
};

/// 恰好 6 位 ASCII 数字。
ASTER_API bool is_oob_code(std::string_view code) noexcept;

/// 对称派生 6 位比对码：pin 按字典序排列，保证双方从同一组输入得到同一结果。
/// 返回空串表示输入不合法。
ASTER_API std::string derive_oob_code(std::string_view spki_a, std::string_view spki_b,
                                      std::string_view nonce);

/// 恒定时间比对两个 6 位数字码（防止按字符提前退出泄露比对进度）。
ASTER_API OobVerdict compare_oob_code(std::string_view local_code,
                                      std::string_view peer_code) noexcept;

/// 编码 / 解码 OOB 帧（确定性 JSON，受 kOobMaxFrameBytes 约束）。
/// 第一段交换公钥身份（OobOffer），第二段交换由双方 SPKI 派生的 6 位数字码（OobConfirm）。
ASTER_API bool encode_oob_offer(const OobOffer& offer, std::string* out);
ASTER_API OobVerdict decode_oob_offer(std::string_view frame, OobOffer* out);
ASTER_API bool encode_oob_confirm(std::string_view code, std::string* out);
ASTER_API OobVerdict decode_oob_confirm(std::string_view frame, std::string* code);

/// 一次 OOB 配对会话的状态机；不含线程、时钟或传输。
/// 流程：local_offer() → accept_peer_offer() → confirm_numeric_code()，
/// 只有通过数字比对后才输出对端已认证的 SPKI pin。
class ASTER_API OobPairingSession {
public:
    OobPairingSession(std::string device_id, std::string alias,
                      std::string certificate_fingerprint, std::string spki_pin,
                      std::string nonce);

    bool valid() const noexcept { return valid_; }
    const std::string& nonce() const noexcept { return nonce_; }
    const std::string& spki_pin() const noexcept { return spki_pin_; }

    std::string local_offer() const;
    std::string expected_code(std::string_view peer_spki_pin) const;
    OobVerdict accept_peer_offer(std::string_view frame, OobOffer* peer_out);
    /// 仅在 accept_peer_offer 成功后可用：比对两端界面显示的 6 位数字码。
    OobVerdict confirm_numeric_code(std::string_view peer_displayed_code) const;
    /// 人工比对通过后返回已认证的对端 SPKI pin；否则为空。
    const std::string& confirmed_peer_pin() const noexcept { return confirmed_peer_pin_; }

private:
    std::string device_id_;
    std::string alias_;
    std::string cert_fingerprint_;
    std::string spki_pin_;
    std::string nonce_;
    std::string confirmed_peer_pin_;
    bool valid_{false};
};

/// 确定性一致性向量（JSON + SHA-256，CI 固定摘要，保证三平台 U1 一致）。
ASTER_API std::string oob_conformance_vector();

} // namespace aster::sync
