#include <aster/sync/identity.hpp>

#include <utility>

namespace aster::sync {

bool TrustStore::expired(const Invitation& inv, std::uint64_t now_ms) const noexcept {
    return now_ms >= inv.expires_at_ms;
}

Invitation* TrustStore::find_invitation(std::string_view room_id, std::uint64_t now_ms) noexcept {
    const auto it = invitations_.find(room_id);
    if (it == invitations_.end()) return nullptr;
    Invitation& inv = it->second;
    if (inv.consumed || expired(inv, now_ms)) return nullptr;
    return &inv;
}

bool TrustStore::create_invitation(std::string room_id, std::string psk,
                                   std::string peer_fingerprint, std::string pin,
                                   std::uint64_t now_ms) {
    if (room_id.empty() || psk.empty() || peer_fingerprint.empty()) return false;
    if (invitations_.contains(room_id)) return false;
    Invitation inv;
    inv.room_id = std::move(room_id);
    inv.psk = std::move(psk);
    inv.peer_fingerprint = std::move(peer_fingerprint);
    inv.pin = std::move(pin);
    inv.expires_at_ms = now_ms + kInviteTtlMs;
    invitations_.emplace(inv.room_id, std::move(inv));
    return true;
}

PinResult TrustStore::verify_pin(std::string_view room_id, std::string_view pin,
                                 std::uint64_t now_ms) noexcept {
    const auto it = invitations_.find(room_id);
    if (it == invitations_.end()) return PinResult::UnknownInvite;
    Invitation& inv = it->second;
    if (inv.consumed) return PinResult::Consumed;
    if (expired(inv, now_ms)) return PinResult::Expired;
    if (inv.pin_attempts >= kPinMaxAttempts) return PinResult::TooManyAttempts;
    ++inv.pin_attempts;
    if (pin != inv.pin) return PinResult::WrongPin;
    inv.pin_passed = true;
    return PinResult::Ok;
}

bool TrustStore::confirm_local(std::string_view room_id, std::uint64_t now_ms) noexcept {
    auto* inv = find_invitation(room_id, now_ms);
    if (inv == nullptr) return false;
    inv->local_confirmed = true;
    return true;
}

bool TrustStore::confirm_remote(std::string_view room_id, std::uint64_t now_ms) noexcept {
    auto* inv = find_invitation(room_id, now_ms);
    if (inv == nullptr) return false;
    inv->remote_confirmed = true;
    return true;
}

std::optional<TrustEntry> TrustStore::activate(std::string_view room_id,
                                               std::string_view pinned_key_hash,
                                               std::uint64_t now_ms) {
    Invitation* inv = find_invitation(room_id, now_ms);
    if (inv == nullptr || !inv->pin_passed || !inv->local_confirmed ||
        !inv->remote_confirmed || pinned_key_hash.empty()) {
        return std::nullopt;
    }
    // 原子消费邀请；并发候选不能覆盖正在确认的对端公钥
    inv->consumed = true;
    TrustEntry e;
    e.fingerprint = inv->peer_fingerprint;
    e.pinned_key_hash = std::string{pinned_key_hash};
    e.pair_id = inv->room_id;
    e.state = TrustState::Active;
    e.sync_scope = {"documents", "preferences"};
    trusted_.insert_or_assign(e.fingerprint, e);
    return e;
}

KeyCheck TrustStore::verify_key(std::string_view fingerprint,
                                std::string_view presented_key_hash) const noexcept {
    const auto it = trusted_.find(fingerprint);
    if (it == trusted_.end()) return KeyCheck::FirstContact;
    if (it->second.state == TrustState::Revoked) return KeyCheck::Revoked;
    if (it->second.state != TrustState::Active) return KeyCheck::FirstContact;
    return it->second.pinned_key_hash == presented_key_hash ? KeyCheck::Match
                                                            : KeyCheck::Mismatch;
}

bool TrustStore::revoke(std::string_view fingerprint) noexcept {
    const auto it = trusted_.find(fingerprint);
    if (it == trusted_.end()) return false;
    it->second.state = TrustState::Revoked;
    return true;
}

bool TrustStore::is_active(std::string_view fingerprint) const noexcept {
    const auto it = trusted_.find(fingerprint);
    return it != trusted_.end() && it->second.state == TrustState::Active;
}

std::optional<TrustEntry> TrustStore::entry(std::string_view fingerprint) const {
    const auto it = trusted_.find(fingerprint);
    return it == trusted_.end() ? std::nullopt : std::optional<TrustEntry>{it->second};
}

bool TrustStore::consume_nonce(std::string_view nonce) noexcept {
    if (nonce.empty()) return false;
    if (nonce_set_.contains(nonce)) return false;
    nonce_order_.emplace_back(nonce);
    nonce_set_.insert(std::string{nonce});
    while (nonce_order_.size() > kNonceCacheSize) {
        nonce_set_.erase(nonce_order_.front());
        nonce_order_.pop_front();
    }
    return true;
}

std::size_t TrustStore::trusted_count() const noexcept {
    std::size_t n = 0;
    for (const auto& [key, value] : trusted_) {
        (void)key;
        if (value.state == TrustState::Active) ++n;
    }
    return n;
}

} // namespace aster::sync
