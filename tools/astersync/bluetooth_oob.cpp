// ADR-014: transport-independent Bluetooth OOB exchange logic.
// Kept separate from the platform RFCOMM adapter so the protocol can be verified
// without Bluetooth hardware while sharing the exact same code path.

#include "bluetooth_oob.hpp"

#include <aster/base/sha256.hpp>

#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <random>
#include <string>
#include <string_view>
#include <utility>

namespace aster::sync::platform {

bool exchange_oob_frames(const OobRead& receive, const OobWrite& send,
                         const TlsIdentity& local, std::string_view nonce,
                         OobResult* out, std::string* error) {
    if (out == nullptr || error == nullptr || !receive || !send) {
        if (error != nullptr) *error = "invalid OOB exchange arguments";
        return false;
    }
    *out = OobResult{};
    OobPairingSession session(local.device_id, local.alias, local.fingerprint,
                              local.public_key_hash, std::string{nonce});
    if (!session.valid()) {
        *error = "invalid local OOB identity or nonce";
        return false;
    }
    const std::string local_frame = session.local_offer();
    if (!send(local_frame, error)) return false;
    std::string peer_frame;
    if (!receive(&peer_frame, error)) return false;
    OobOffer peer;
    const OobVerdict offer_verdict = session.accept_peer_offer(peer_frame, &peer);
    if (offer_verdict != OobVerdict::Match) {
        *error = "OOB offer rejected: " + std::string{oob_verdict_name(offer_verdict)};
        return false;
    }
    const std::string expected = session.expected_code(peer.spki_pin);
    std::string confirm_frame;
    if (!encode_oob_confirm(expected, &confirm_frame) || !send(confirm_frame, error)) {
        if (error->empty()) *error = "failed to encode OOB confirm frame";
        return false;
    }
    std::string peer_confirm_frame;
    if (!receive(&peer_confirm_frame, error)) return false;
    std::string peer_code;
    if (decode_oob_confirm(peer_confirm_frame, &peer_code) != OobVerdict::Match) {
        *error = "OOB confirm frame rejected: malformed";
        return false;
    }
    const OobVerdict numeric_verdict = session.confirm_numeric_code(peer_code);
    if (numeric_verdict != OobVerdict::Match) {
        *error = "OOB numeric comparison rejected: " +
                 std::string{oob_verdict_name(numeric_verdict)};
        return false;
    }
    out->local = local;
    out->peer = TlsIdentity{};
    out->peer.device_id = peer.device_id;
    out->peer.alias = peer.alias;
    out->peer.certificate_pem.clear();
    out->peer.fingerprint = peer.certificate_fingerprint;
    out->peer.public_key_hash = peer.spki_pin;
    out->code = expected;
    out->peer_code = peer_code;
    out->nonce = std::string{nonce};
    out->verdict = numeric_verdict;
    return true;
}

std::string make_oob_nonce() {
    std::random_device rd;
    std::array<std::uint32_t, 8u> entropy{};
    const auto now = static_cast<std::uint64_t>(
        std::chrono::steady_clock::now().time_since_epoch().count());
    for (auto& word : entropy) {
        word = (rd() << 16) ^ rd() ^ static_cast<std::uint32_t>(now & 0xffffffffull);
    }
    const auto digest = base::sha256(reinterpret_cast<const std::uint8_t*>(entropy.data()),
                                     entropy.size() * sizeof(std::uint32_t));
    return digest.hex().substr(0, kOobNonceHexLength);
}

} // namespace aster::sync::platform
