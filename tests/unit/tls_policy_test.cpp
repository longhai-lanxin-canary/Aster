#include "test_framework.hpp"

#include <aster/base/sha256.hpp>
#include <aster/sync/json.hpp>
#include <aster/sync/tls_policy.hpp>

#include <string>
#include <string_view>

using namespace aster;

namespace {

std::string pin_of(char c) {
    return std::string(sync::kTlsPinHexLength, c);
}

bool contains(std::string_view haystack, std::string_view needle) {
    return haystack.find(needle) != std::string_view::npos;
}

void test_pin_policy() {
    const std::string good = pin_of('a');
    const std::string other = pin_of('b');

    sync::TlsPeerPolicy pinned;
    pinned.expected_pin = good;
    ASTER_CHECK(sync::evaluate_tls_pin(good, pinned) == sync::TlsVerdict::Allow);
    ASTER_CHECK(sync::evaluate_tls_pin(other, pinned) == sync::TlsVerdict::PinMismatch);

    sync::TlsPeerPolicy first_contact;
    first_contact.allow_first_contact = true;
    ASTER_CHECK(sync::evaluate_tls_pin(good, first_contact) == sync::TlsVerdict::FirstContact);

    sync::TlsPeerPolicy strict;
    ASTER_CHECK(sync::evaluate_tls_pin(good, strict) == sync::TlsVerdict::PinMismatch);

    sync::TlsPeerPolicy revoked;
    revoked.expected_pin = good;
    revoked.revoked = true;
    ASTER_CHECK(sync::evaluate_tls_pin(good, revoked) == sync::TlsVerdict::Revoked);

    // 畸形 / 大小写不合规的摘要一律按无效证书处理，绝不放行。
    ASTER_CHECK(sync::evaluate_tls_pin("not-a-pin", first_contact) ==
                sync::TlsVerdict::InvalidCertificate);
    ASTER_CHECK(sync::evaluate_tls_pin(std::string(63u, 'a'), first_contact) ==
                sync::TlsVerdict::InvalidCertificate);
    ASTER_CHECK(sync::evaluate_tls_pin(std::string(64u, 'A'), first_contact) ==
                sync::TlsVerdict::InvalidCertificate);
    sync::TlsPeerPolicy malformed_pinned;
    malformed_pinned.expected_pin = "zz";
    ASTER_CHECK(sync::evaluate_tls_pin(good, malformed_pinned) ==
                sync::TlsVerdict::InvalidCertificate);

    // 持久化信任台账驱动的公钥集合：已知集合内严格放行，集合外拒绝 TOFU，撤销优先。
    sync::TlsPeerPolicy trusted_set;
    trusted_set.allow_first_contact = true;
    trusted_set.trusted_pins.push_back(good);
    ASTER_CHECK(sync::evaluate_tls_pin(good, trusted_set) == sync::TlsVerdict::Allow);
    ASTER_CHECK(sync::evaluate_tls_pin(other, trusted_set) == sync::TlsVerdict::PinMismatch);
    trusted_set.revoked_pins.push_back(good);
    ASTER_CHECK(sync::evaluate_tls_pin(good, trusted_set) == sync::TlsVerdict::Revoked);
    trusted_set.revoked_pins.clear();
    trusted_set.revoked_pins.push_back("not-a-pin");
    ASTER_CHECK(sync::evaluate_tls_pin(good, trusted_set) ==
                sync::TlsVerdict::InvalidCertificate);
    sync::TlsPeerPolicy malformed_trusted;
    malformed_trusted.trusted_pins.push_back("zz");
    ASTER_CHECK(sync::evaluate_tls_pin(good, malformed_trusted) ==
                sync::TlsVerdict::InvalidCertificate);
}

void test_verdict_names() {
    ASTER_CHECK(sync::tls_verdict_name(sync::TlsVerdict::Allow) == "allow");
    ASTER_CHECK(sync::tls_verdict_name(sync::TlsVerdict::FirstContact) == "first-contact");
    ASTER_CHECK(sync::tls_verdict_name(sync::TlsVerdict::PinMismatch) == "pin-mismatch");
    ASTER_CHECK(sync::tls_verdict_name(sync::TlsVerdict::InvalidCertificate) ==
                "invalid-certificate");
    ASTER_CHECK(sync::tls_verdict_name(sync::TlsVerdict::Revoked) == "revoked");
    ASTER_CHECK(sync::tls_verdict_name(sync::TlsVerdict::HandshakeFailed) == "handshake-failed");
}

void test_conformance_vector() {
    const std::string vector = sync::tls_conformance_vector();
    const std::size_t split = vector.find('\n');
    ASTER_CHECK(split != std::string::npos);
    if (split == std::string::npos) return;
    const std::string json = vector.substr(0, split);
    const std::string digest = vector.substr(split + 1);
    ASTER_CHECK(digest.size() == 64u);
    ASTER_CHECK(digest == base::sha256(std::string_view{json}).hex());
    // 确定性：跨次、跨平台必须逐字节一致（U1 契约向量）。
    ASTER_CHECK(vector == sync::tls_conformance_vector());
    ASTER_CHECK(digest.find('\n') == std::string::npos);

    const auto root = sync::Json::parse(json);
    ASTER_CHECK(root.has_value());
    if (!root) return;
    const auto* version = root->find("contractVersion");
    ASTER_CHECK(version != nullptr && version->as_string() == "1.0");
    const auto* min_version = root->find("minVersion");
    ASTER_CHECK(min_version != nullptr && min_version->as_string() == "TLSv1.3");
    const auto* algorithm = root->find("certKeyAlgorithm");
    ASTER_CHECK(algorithm != nullptr && algorithm->as_string() == "ECDSA-P256");
    const auto* signature = root->find("certSignatureAlgorithm");
    ASTER_CHECK(signature != nullptr && signature->as_string() == "ecdsa-with-SHA256");
    const auto* mutual = root->find("mutualAuth");
    ASTER_CHECK(mutual != nullptr && mutual->type() == sync::JsonType::Bool &&
                mutual->as_bool());
    const auto* fallback = root->find("plaintextFallback");
    ASTER_CHECK(fallback != nullptr && fallback->type() == sync::JsonType::Bool &&
                !fallback->as_bool());
    const auto* pin_length = root->find("pinHexLength");
    ASTER_CHECK(pin_length != nullptr && pin_length->as_int() == 64);
    const auto* max_pem = root->find("maxCertificatePemBytes");
    ASTER_CHECK(max_pem != nullptr && max_pem->as_int() == 8192);

    const auto* checks = root->find("checks");
    ASTER_CHECK(checks != nullptr && checks->type() == sync::JsonType::Object);
    if (checks != nullptr) {
        const auto* allow = checks->find("allow");
        ASTER_CHECK(allow != nullptr && allow->as_string() == "allow");
        const auto* first = checks->find("firstContact");
        ASTER_CHECK(first != nullptr && first->as_string() == "first-contact");
        const auto* mismatch = checks->find("pinMismatch");
        ASTER_CHECK(mismatch != nullptr && mismatch->as_string() == "pin-mismatch");
        const auto* strict = checks->find("strictFirstContact");
        ASTER_CHECK(strict != nullptr && strict->as_string() == "pin-mismatch");
        const auto* revoked = checks->find("revoked");
        ASTER_CHECK(revoked != nullptr && revoked->as_string() == "revoked");
        const auto* malformed = checks->find("malformedPin");
        ASTER_CHECK(malformed != nullptr && malformed->as_string() == "invalid-certificate");
        const auto* trusted_allow = checks->find("trustedSetAllow");
        ASTER_CHECK(trusted_allow != nullptr && trusted_allow->as_string() == "allow");
        const auto* trusted_mismatch = checks->find("trustedSetMismatch");
        ASTER_CHECK(trusted_mismatch != nullptr && trusted_mismatch->as_string() == "pin-mismatch");
        const auto* revoked_set = checks->find("revokedSet");
        ASTER_CHECK(revoked_set != nullptr && revoked_set->as_string() == "revoked");
    }
    const auto* verdicts = root->find("verdicts");
    ASTER_CHECK(verdicts != nullptr && verdicts->type() == sync::JsonType::Array);
    if (verdicts != nullptr) {
        ASTER_CHECK(verdicts->as_array().size() == 6u);
        ASTER_CHECK(verdicts->as_array().front().as_string() == "allow");
        ASTER_CHECK(verdicts->as_array().back().as_string() == "handshake-failed");
    }
    ASTER_CHECK(contains(json, "\"pinHexLength\":64"));
}

} // namespace

void register_tls_policy_tests() {
    ASTER_CASE("sync S1: TLS pin policy verdicts (ADR-017)", test_pin_policy);
    ASTER_CASE("sync S1: TLS verdict names", test_verdict_names);
    ASTER_CASE("sync S1: TLS conformance vector is deterministic", test_conformance_vector);
}
