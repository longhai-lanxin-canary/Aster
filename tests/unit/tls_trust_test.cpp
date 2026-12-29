#include "test_framework.hpp"

#include <aster/base/sha256.hpp>
#include <aster/sync/tls_policy.hpp>
#include <aster/sync/trust_db.hpp>

#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <string_view>

using namespace aster;

namespace {

namespace fs = std::filesystem;

struct TempDir {
    fs::path path;
    explicit TempDir(std::string_view tag) {
        path = fs::temp_directory_path() / ("aster-tls-trust-" + std::string{tag});
        std::error_code ec;
        fs::remove_all(path, ec);
        fs::create_directories(path, ec);
    }
    ~TempDir() {
        std::error_code ec;
        fs::remove_all(path, ec);
    }
};

std::string read_text(const fs::path& path) {
    std::ifstream in{path, std::ios::binary};
    return std::string{std::istreambuf_iterator<char>{in}, std::istreambuf_iterator<char>{}};
}

void write_text(const fs::path& path, std::string_view text) {
    std::ofstream out{path, std::ios::binary | std::ios::trunc};
    out.write(text.data(), static_cast<std::streamsize>(text.size()));
}

std::string hex_of(std::string_view seed) {
    return base::sha256(reinterpret_cast<const std::uint8_t*>(seed.data()), seed.size()).hex();
}

void test_bind_tls_identity() {
    TempDir dir{"bind"};
    const fs::path path = dir.path / "trust.db";
    sync::TrustDatabase db{path.string()};
    ASTER_CHECK(db.load().has_value());

    const std::string cert_fp = hex_of("real-ecdsa-cert-der");
    const std::string spki_pin = hex_of("real-ecdsa-spki-der");
    auto uninitialized = db.bind_tls_identity(cert_fp, spki_pin);
    ASTER_CHECK(!uninitialized.has_value());
    ASTER_CHECK(uninitialized.error().code == base::ErrorCode::InvalidArgument);

    ASTER_CHECK(db.create_identity("devA", "Device A").has_value());
    ASTER_CHECK(db.identity().key_source == "placeholder");
    ASTER_CHECK(!db.is_tls_bound());

    auto malformed = db.bind_tls_identity("short", spki_pin);
    ASTER_CHECK(!malformed.has_value());
    ASTER_CHECK(malformed.error().code == base::ErrorCode::InvalidArgument);

    auto bound = db.bind_tls_identity(cert_fp, spki_pin);
    ASTER_CHECK(bound.has_value());
    if (bound) {
        ASTER_CHECK(bound.value().fingerprint == cert_fp);
        ASTER_CHECK(bound.value().key_hash == spki_pin);
        ASTER_CHECK(bound.value().key_source == "tls-spki");
    }
    ASTER_CHECK(db.is_tls_bound());
    ASTER_CHECK(read_text(path).find("\"keySource\":\"tls-spki\"") != std::string::npos);

    sync::TrustDatabase reopened{path.string()};
    ASTER_CHECK(reopened.load().has_value());
    ASTER_CHECK(reopened.is_tls_bound());
    ASTER_CHECK(reopened.identity().fingerprint == cert_fp);
    ASTER_CHECK(reopened.identity().key_hash == spki_pin);

    // 同一身份重复绑定幂等，身份漂移必须被拒绝。
    ASTER_CHECK(reopened.bind_tls_identity(cert_fp, spki_pin).has_value());
    auto drift = reopened.bind_tls_identity(hex_of("another-cert"), spki_pin);
    ASTER_CHECK(!drift.has_value());
    ASTER_CHECK(drift.error().code == base::ErrorCode::AlreadyExists);
    ASTER_CHECK(reopened.identity().fingerprint == cert_fp);

    // trust-init 重复调用不得把真实 TLS 身份回退为占位摘要。
    auto reinit = reopened.create_identity("devA", "Device A Renamed");
    ASTER_CHECK(reinit.has_value());
    ASTER_CHECK(reinit.value().key_source == "tls-spki");
    ASTER_CHECK(reinit.value().fingerprint == cert_fp);
    ASTER_CHECK(reinit.value().key_hash == spki_pin);
    ASTER_CHECK(reopened.is_tls_bound());
    auto different_device = reopened.create_identity("devB", "Device B");
    ASTER_CHECK(!different_device.has_value());
    ASTER_CHECK(different_device.error().code == base::ErrorCode::AlreadyExists);
}

void test_tofu_peer_persistence() {
    TempDir dir{"tofu"};
    const fs::path path = dir.path / "trust.db";
    sync::TrustDatabase db{path.string()};
    ASTER_CHECK(db.load().has_value());
    ASTER_CHECK(db.create_identity("devA", "Device A").has_value());

    const std::string peer_fp = hex_of("peer-cert-der");
    const std::string pin = hex_of("peer-spki-der");
    auto first = db.record_tofu_peer(peer_fp, pin, 0u);
    ASTER_CHECK(first.has_value());
    if (first) {
        ASTER_CHECK(first.value().fingerprint == peer_fp);
        ASTER_CHECK(first.value().pinned_key_hash == pin);
        ASTER_CHECK(first.value().state == sync::TrustState::Active);
        ASTER_CHECK(first.value().pair_id == "tofu:" + pin.substr(0, 16));
        ASTER_CHECK(first.value().sync_scope.size() == 2u);
    }
    ASTER_CHECK(db.trusted_pins().size() == 1u);
    ASTER_CHECK(db.trusted_pins().front() == pin);
    ASTER_CHECK(db.revoked_pins().empty());

    // 跨重启后仍为已钉扎状态，重复 TOFU 幂等。
    sync::TrustDatabase reopened{path.string()};
    ASTER_CHECK(reopened.load().has_value());
    ASTER_CHECK(reopened.record_tofu_peer(peer_fp, pin, 0u).has_value());
    ASTER_CHECK(reopened.trusted_pins().size() == 1u);

    // 同一公钥绑定其他设备、同一设备换密钥，均不得静默覆盖。
    auto pin_steal = reopened.record_tofu_peer(hex_of("other-peer-cert"), pin, 0u);
    ASTER_CHECK(!pin_steal.has_value());
    ASTER_CHECK(pin_steal.error().code == base::ErrorCode::AlreadyExists);
    auto key_rotation = reopened.record_tofu_peer(peer_fp, hex_of("other-spki"), 0u);
    ASTER_CHECK(!key_rotation.has_value());
    ASTER_CHECK(key_rotation.error().code == base::ErrorCode::AlreadyExists);
    ASTER_CHECK(reopened.revoke(peer_fp).has_value());

    // 撤销后持久化到 revoked_pins，且不能被 TOFU 复活。
    sync::TrustDatabase after_revoke{path.string()};
    ASTER_CHECK(after_revoke.load().has_value());
    ASTER_CHECK(after_revoke.trusted_pins().empty());
    ASTER_CHECK(after_revoke.revoked_pins().size() == 1u);
    ASTER_CHECK(after_revoke.revoked_pins().front() == pin);
    auto revive = after_revoke.record_tofu_peer(peer_fp, pin, 0u);
    ASTER_CHECK(!revive.has_value());
    ASTER_CHECK(revive.error().code == base::ErrorCode::AlreadyExists);
    ASTER_CHECK(after_revoke.verify_key(peer_fp, pin) == sync::KeyCheck::Revoked);
}

void test_policy_driven_by_ledger() {
    TempDir dir{"policy"};
    const fs::path path = dir.path / "trust.db";
    sync::TrustDatabase db{path.string()};
    ASTER_CHECK(db.load().has_value());
    ASTER_CHECK(db.create_identity("devA", "Device A").has_value());

    const std::string known = hex_of("known-spki");
    const std::string unknown = hex_of("unknown-spki");
    ASTER_CHECK(db.record_tofu_peer(hex_of("known-cert"), known, 0u).has_value());

    sync::TlsPeerPolicy policy;
    policy.allow_first_contact = true;
    policy.trusted_pins = db.trusted_pins();
    policy.revoked_pins = db.revoked_pins();
    ASTER_CHECK(sync::evaluate_tls_pin(known, policy) == sync::TlsVerdict::Allow);
    ASTER_CHECK(sync::evaluate_tls_pin(unknown, policy) == sync::TlsVerdict::PinMismatch);

    // 空台账允许首次接触；一旦记录，未知公钥不再放行 TOFU。
    sync::TlsPeerPolicy fresh;
    fresh.allow_first_contact = true;
    ASTER_CHECK(sync::evaluate_tls_pin(unknown, fresh) == sync::TlsVerdict::FirstContact);

    ASTER_CHECK(db.revoke(hex_of("known-cert")).has_value());
    policy.trusted_pins = db.trusted_pins();
    policy.revoked_pins = db.revoked_pins();
    ASTER_CHECK(sync::evaluate_tls_pin(known, policy) == sync::TlsVerdict::Revoked);
}

void test_legacy_key_source_compatibility() {
    TempDir dir{"legacy"};
    const fs::path path = dir.path / "trust.db";
    sync::TrustDatabase db{path.string()};
    ASTER_CHECK(db.load().has_value());
    ASTER_CHECK(db.create_identity("devA", "Device A").has_value());
    const std::string legacy = read_text(path);
    const std::string field = ",\"keySource\":\"placeholder\"";
    const std::size_t pos = legacy.find(field);
    ASTER_CHECK(pos != std::string::npos);
    if (pos != std::string::npos) {
        write_text(path, legacy.substr(0, pos) +
                             legacy.substr(pos + field.size()));
    }

    sync::TrustDatabase old_db{path.string()};
    ASTER_CHECK(old_db.load().has_value());
    ASTER_CHECK(old_db.identity().key_source == "placeholder");
    ASTER_CHECK(!old_db.is_tls_bound());

    std::string bad = legacy;
    const std::size_t bad_pos = bad.find("\"keySource\":\"placeholder\"");
    ASTER_CHECK(bad_pos != std::string::npos);
    bad.replace(bad_pos, std::string{"\"keySource\":\"placeholder\""}.size(),
                "\"keySource\":\"bogus\"");
    write_text(path, bad);
    sync::TrustDatabase bad_db{path.string()};
    auto loaded = bad_db.load();
    ASTER_CHECK(!loaded.has_value());
    ASTER_CHECK(loaded.error().code == base::ErrorCode::CorruptData);
}

} // namespace

void register_tls_trust_tests() {
    ASTER_CASE("sync S1: trust.db binds real TLS identity (ADR-017)", test_bind_tls_identity);
    ASTER_CASE("sync S1: TOFU peer pins survive restarts and revocation",
               test_tofu_peer_persistence);
    ASTER_CASE("sync S1: mTLS policy driven by persistent trust ledger",
               test_policy_driven_by_ledger);
    ASTER_CASE("sync S1: legacy placeholder trust.db remains readable",
               test_legacy_key_source_compatibility);
}
