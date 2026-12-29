#include "test_framework.hpp"

#include <aster/base/sha256.hpp>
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
        path = fs::temp_directory_path() / ("aster-trust-" + std::string{tag});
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

std::string key_of(std::string_view seed) {
    return base::sha256(reinterpret_cast<const std::uint8_t*>(seed.data()), seed.size()).hex();
}

bool contains(std::string_view haystack, std::string_view needle) {
    return haystack.find(needle) != std::string_view::npos;
}

void test_identity_persistence() {
    TempDir dir{"identity"};
    const fs::path path = dir.path / "trust.db";
    sync::TrustDatabase db{path.string()};
    auto loaded = db.load();
    ASTER_CHECK(loaded.has_value());
    ASTER_CHECK(!db.has_identity());

    auto created = db.create_identity("devA", "Device A");
    ASTER_CHECK(created.has_value());
    if (!created) return;
    ASTER_CHECK(created.value().device_id == "devA");
    ASTER_CHECK(created.value().alias == "Device A");
    ASTER_CHECK(created.value().fingerprint == key_of("aster-device-fingerprint:devA"));
    ASTER_CHECK(created.value().key_hash == key_of("aster-device-key:devA"));
    ASTER_CHECK(created.value().fingerprint.size() == 64u);

    const std::string first = read_text(path);
    ASTER_CHECK(db.save().has_value());
    ASTER_CHECK(read_text(path) == first);   // 确定性序列化

    sync::TrustDatabase reopened{path.string()};
    ASTER_CHECK(reopened.load().has_value());
    ASTER_CHECK(reopened.has_identity());
    ASTER_CHECK(reopened.identity().device_id == "devA");
    ASTER_CHECK(reopened.identity().alias == "Device A");
    ASTER_CHECK(reopened.identity().fingerprint == created.value().fingerprint);

    auto conflict = reopened.create_identity("devB", "Device B");
    ASTER_CHECK(!conflict.has_value());
    ASTER_CHECK(conflict.error().code == base::ErrorCode::AlreadyExists);

    auto renamed = reopened.create_identity("devA", "Device A Renamed");
    ASTER_CHECK(renamed.has_value());
    sync::TrustDatabase reopened2{path.string()};
    ASTER_CHECK(reopened2.load().has_value());
    ASTER_CHECK(reopened2.identity().alias == "Device A Renamed");
    ASTER_CHECK(reopened2.identity().fingerprint == created.value().fingerprint);
}

void test_invitation_pin_hash_and_attempts() {
    TempDir dir{"pin"};
    const fs::path path = dir.path / "trust.db";
    sync::TrustDatabase db{path.string()};
    ASTER_CHECK(db.load().has_value());
    ASTER_CHECK(db.create_identity("devA", "Device A").has_value());

    auto invited = db.create_invitation("room1", "peer-fp", "123456", 1000);
    ASTER_CHECK(invited.has_value() && invited.value());
    const std::string text = read_text(path);
    ASTER_CHECK(!contains(text, "123456"));        // 明文 PIN 绝不落盘
    ASTER_CHECK(contains(text, "pinHash"));
    ASTER_CHECK(contains(text, "pskHash"));

    sync::TrustDatabase reopened{path.string()};
    ASTER_CHECK(reopened.load().has_value());
    ASTER_CHECK(reopened.store().invitation_count() == 1);
    ASTER_CHECK(reopened.pending_invitations().size() == 1);

    auto wrong = reopened.verify_pin("room1", "000000", 1100);
    ASTER_CHECK(wrong.has_value() && wrong.value() == sync::PinResult::WrongPin);
    sync::TrustDatabase reopened2{path.string()};
    ASTER_CHECK(reopened2.load().has_value());
    ASTER_CHECK(reopened2.store().invitations().front().pin_attempts == 1);

    auto wrong2 = reopened2.verify_pin("room1", "111111", 1200);
    ASTER_CHECK(wrong2.has_value() && wrong2.value() == sync::PinResult::WrongPin);
    auto wrong3 = reopened2.verify_pin("room1", "222222", 1300);
    ASTER_CHECK(wrong3.has_value() && wrong3.value() == sync::PinResult::WrongPin);
    auto late = reopened2.verify_pin("room1", "123456", 1400);
    ASTER_CHECK(late.has_value() && late.value() == sync::PinResult::TooManyAttempts);

    ASTER_CHECK(reopened2.create_invitation("room2", "peer-fp", "654321", 1500).has_value());
    auto ok = reopened2.verify_pin("room2", "654321", 1600);
    ASTER_CHECK(ok.has_value() && ok.value() == sync::PinResult::Ok);
    sync::TrustDatabase reopened3{path.string()};
    ASTER_CHECK(reopened3.load().has_value());
    ASTER_CHECK(reopened3.store().invitations().size() == 2);
    for (const auto& inv : reopened3.store().invitations()) {
        if (inv.room_id == "room2") ASTER_CHECK(inv.pin_passed);
    }

    ASTER_CHECK(reopened3.create_invitation("room3", "peer-fp", "999999", 2000).has_value());
    auto expired = reopened3.verify_pin("room3", "999999", 2000 + sync::kInviteTtlMs);
    ASTER_CHECK(expired.has_value() && expired.value() == sync::PinResult::Expired);
    auto unknown = reopened3.verify_pin("missing", "999999", 2000);
    ASTER_CHECK(unknown.has_value() && unknown.value() == sync::PinResult::UnknownInvite);
}

void test_full_pairing_across_restarts() {
    TempDir dir{"pairing"};
    const fs::path path = dir.path / "trust.db";
    sync::TrustDatabase db{path.string()};
    ASTER_CHECK(db.load().has_value());
    ASTER_CHECK(db.create_identity("devA", "Device A").has_value());
    ASTER_CHECK(db.create_invitation("room1", "peer-fp", "123456", 1000).has_value());

    auto pin = db.verify_pin("room1", "123456", 1050);
    ASTER_CHECK(pin.has_value() && pin.value() == sync::PinResult::Ok);
    auto local = db.confirm_local("room1", 1100);
    ASTER_CHECK(local.has_value() && local.value());

    // 模拟进程重启：配对状态跨重启保留
    sync::TrustDatabase resumed{path.string()};
    ASTER_CHECK(resumed.load().has_value());
    auto remote = resumed.confirm_remote("room1", 1150);
    ASTER_CHECK(remote.has_value() && remote.value());

    const std::string pinned_key = key_of("peer-public-key");
    sync::TrustDatabase resumed2{path.string()};
    ASTER_CHECK(resumed2.load().has_value());
    auto activated = resumed2.activate("room1", pinned_key, 1200);
    ASTER_CHECK(activated.has_value());
    if (activated) {
        ASTER_CHECK(activated.value().fingerprint == "peer-fp");
        ASTER_CHECK(activated.value().pinned_key_hash == pinned_key);
        ASTER_CHECK(activated.value().state == sync::TrustState::Active);
        ASTER_CHECK(activated.value().pair_id == "room1");
        ASTER_CHECK(activated.value().sync_scope.size() == 2);
    }

    sync::TrustDatabase peer{path.string()};
    ASTER_CHECK(peer.load().has_value());
    ASTER_CHECK(peer.is_active("peer-fp"));
    ASTER_CHECK(peer.verify_key("peer-fp", pinned_key) == sync::KeyCheck::Match);
    ASTER_CHECK(peer.verify_key("peer-fp", key_of("other-key")) == sync::KeyCheck::Mismatch);
    ASTER_CHECK(peer.verify_key("new-peer", pinned_key) == sync::KeyCheck::FirstContact);
    ASTER_CHECK(peer.pending_invitations().empty());

    auto revoked = peer.revoke("peer-fp");
    ASTER_CHECK(revoked.has_value() && revoked.value());
    sync::TrustDatabase after_revoke{path.string()};
    ASTER_CHECK(after_revoke.load().has_value());
    ASTER_CHECK(after_revoke.verify_key("peer-fp", pinned_key) == sync::KeyCheck::Revoked);
    ASTER_CHECK(!after_revoke.is_active("peer-fp"));
    ASTER_CHECK(!after_revoke.activate("room1", pinned_key, 1300).has_value());
}

void test_corrupt_db_rejected() {
    TempDir dir{"corrupt"};
    const fs::path path = dir.path / "trust.db";
    sync::TrustDatabase db{path.string()};
    ASTER_CHECK(db.load().has_value());
    ASTER_CHECK(db.create_identity("devA", "Device A").has_value());
    const std::string valid = read_text(path);

    write_text(path, "{not json");
    sync::TrustDatabase bad1{path.string()};
    auto r1 = bad1.load();
    ASTER_CHECK(!r1.has_value() && r1.error().code == base::ErrorCode::CorruptData);

    write_text(path, "{\"schema\":99,\"device\":{}}");
    sync::TrustDatabase bad2{path.string()};
    auto r2 = bad2.load();
    ASTER_CHECK(!r2.has_value() && r2.error().code == base::ErrorCode::CorruptData);

    std::string shorter = valid;
    const std::size_t fp = shorter.find("\"fingerprint\":\"");
    if (fp != std::string::npos) {
        shorter.replace(fp + 15u, 64u, "z" + std::string(63u, '0'));
    }
    write_text(path, shorter);
    sync::TrustDatabase bad3{path.string()};
    auto r3 = bad3.load();
    ASTER_CHECK(!r3.has_value() && r3.error().code == base::ErrorCode::CorruptData);

    write_text(path, valid);
    sync::TrustDatabase good{path.string()};
    ASTER_CHECK(good.load().has_value());
    ASTER_CHECK(good.identity().device_id == "devA");
}

void test_purge_expired() {
    TempDir dir{"purge"};
    const fs::path path = dir.path / "trust.db";
    sync::TrustDatabase db{path.string()};
    ASTER_CHECK(db.load().has_value());
    ASTER_CHECK(db.create_identity("devA", "Device A").has_value());
    ASTER_CHECK(db.create_invitation("room1", "peer-fp", "111111", 1000).has_value());
    ASTER_CHECK(db.create_invitation("room2", "peer-fp", "222222", 61000).has_value());
    ASTER_CHECK(db.create_invitation("room3", "peer-fp", "333333", 1000).has_value());

    const auto pin = db.verify_pin("room1", "111111", 1100);
    ASTER_CHECK(pin.has_value() && pin.value() == sync::PinResult::Ok);
    ASTER_CHECK(db.confirm_local("room1", 1150).has_value());
    ASTER_CHECK(db.confirm_remote("room1", 1200).has_value());
    ASTER_CHECK(db.activate("room1", key_of("peer-key"), 1250).has_value());

    const std::uint64_t cutoff = 1000 + sync::kInviteTtlMs + 1u;
    ASTER_CHECK(db.purge_expired(cutoff) == 2);   // room1 已消费 + room3 已过期
    sync::TrustDatabase reopened{path.string()};
    ASTER_CHECK(reopened.load().has_value());
    ASTER_CHECK(reopened.store().invitation_count() == 1);
    ASTER_CHECK(reopened.pending_invitations().front().room_id == "room2");
    ASTER_CHECK(reopened.is_active("peer-fp"));
}

} // namespace

void register_trust_db_tests() {
    ASTER_CASE("sync S1: trust.db device identity persistence", test_identity_persistence);
    ASTER_CASE("sync S1: invitation PIN hash and attempt persistence",
               test_invitation_pin_hash_and_attempts);
    ASTER_CASE("sync S1: pairing survives restarts (TOFU / revoke)",
               test_full_pairing_across_restarts);
    ASTER_CASE("sync S1: corrupt trust.db is rejected", test_corrupt_db_rejected);
    ASTER_CASE("sync S1: purge expired and consumed invitations", test_purge_expired);
}
