#include <aster/sync/tls_policy.hpp>

#include <aster/base/sha256.hpp>
#include <aster/sync/json.hpp>

namespace aster::sync {
namespace {

bool is_hex64(std::string_view text) noexcept {
    if (text.size() != kTlsPinHexLength) return false;
    for (const char c : text) {
        if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) return false;
    }
    return true;
}

} // namespace

TlsVerdict evaluate_tls_pin(std::string_view observed_pin,
                            const TlsPeerPolicy& policy) noexcept {
    if (!is_hex64(observed_pin)) return TlsVerdict::InvalidCertificate;
    if (policy.revoked) return TlsVerdict::Revoked;
    for (const auto& pin : policy.revoked_pins) {
        if (!is_hex64(pin)) return TlsVerdict::InvalidCertificate;
        if (pin == observed_pin) return TlsVerdict::Revoked;
    }
    if (!policy.expected_pin.empty()) {
        if (!is_hex64(policy.expected_pin)) return TlsVerdict::InvalidCertificate;
        return observed_pin == policy.expected_pin ? TlsVerdict::Allow : TlsVerdict::PinMismatch;
    }
    if (!policy.trusted_pins.empty()) {
        bool found = false;
        for (const auto& pin : policy.trusted_pins) {
            if (!is_hex64(pin)) return TlsVerdict::InvalidCertificate;
            if (pin == observed_pin) found = true;
        }
        // 已知信任集合存在时不允许对未知公钥做 TOFU，防止降级绕过。
        return found ? TlsVerdict::Allow : TlsVerdict::PinMismatch;
    }
    return policy.allow_first_contact ? TlsVerdict::FirstContact : TlsVerdict::PinMismatch;
}

std::string tls_conformance_vector() {
    const std::string pin_a(64u, 'a');
    const std::string pin_b(64u, 'b');
    TlsPeerPolicy pinned;
    pinned.expected_pin = pin_a;
    TlsPeerPolicy first_contact;
    first_contact.allow_first_contact = true;
    TlsPeerPolicy strict;
    TlsPeerPolicy revoked;
    revoked.expected_pin = pin_a;
    revoked.revoked = true;
    TlsPeerPolicy trusted_set;
    trusted_set.allow_first_contact = true;
    trusted_set.trusted_pins.push_back(pin_a);
    TlsPeerPolicy revoked_set;
    revoked_set.allow_first_contact = true;
    revoked_set.trusted_pins.push_back(pin_a);
    revoked_set.revoked_pins.push_back(pin_a);

    Json verdicts = Json::array_value();
    for (const auto v : {TlsVerdict::Allow, TlsVerdict::FirstContact, TlsVerdict::PinMismatch,
                         TlsVerdict::InvalidCertificate, TlsVerdict::Revoked,
                         TlsVerdict::HandshakeFailed}) {
        verdicts.push(Json::string_value(std::string{tls_verdict_name(v)}));
    }

    Json checks = Json::object_value();
    checks.set("allow", Json::string_value(
        std::string{tls_verdict_name(evaluate_tls_pin(pin_a, pinned))}));
    checks.set("firstContact", Json::string_value(
        std::string{tls_verdict_name(evaluate_tls_pin(pin_b, first_contact))}));
    checks.set("pinMismatch", Json::string_value(
        std::string{tls_verdict_name(evaluate_tls_pin(pin_b, pinned))}));
    checks.set("strictFirstContact", Json::string_value(
        std::string{tls_verdict_name(evaluate_tls_pin(pin_a, strict))}));
    checks.set("revoked", Json::string_value(
        std::string{tls_verdict_name(evaluate_tls_pin(pin_a, revoked))}));
    checks.set("malformedPin", Json::string_value(
        std::string{tls_verdict_name(evaluate_tls_pin("not-a-pin", pinned))}));
    checks.set("trustedSetAllow", Json::string_value(
        std::string{tls_verdict_name(evaluate_tls_pin(pin_a, trusted_set))}));
    checks.set("trustedSetMismatch", Json::string_value(
        std::string{tls_verdict_name(evaluate_tls_pin(pin_b, trusted_set))}));
    checks.set("revokedSet", Json::string_value(
        std::string{tls_verdict_name(evaluate_tls_pin(pin_a, revoked_set))}));

    Json root = Json::object_value();
    root.set("contractVersion", Json::string_value(std::string{kTlsContractVersion}));
    root.set("checks", std::move(checks));
    root.set("certKeyAlgorithm", Json::string_value(std::string{kTlsCertKeyAlgorithm}));
    root.set("certSignatureAlgorithm",
             Json::string_value(std::string{kTlsCertSignatureAlgorithm}));
    root.set("maxCertificatePemBytes", Json::int_value(static_cast<std::int64_t>(kMaxCertificatePemBytes)));
    root.set("minVersion", Json::string_value(std::string{kTlsMinVersion}));
    root.set("mutualAuth", Json::boolean_value(true));
    root.set("pinHexLength", Json::int_value(static_cast<std::int64_t>(kTlsPinHexLength)));
    root.set("plaintextFallback", Json::boolean_value(false));
    root.set("verdicts", std::move(verdicts));
    const std::string encoded = root.encode();
    return encoded + "\n" +
           base::sha256(reinterpret_cast<const std::uint8_t*>(encoded.data()), encoded.size())
               .hex();
}

} // namespace aster::sync
