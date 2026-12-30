#include <aster/sync/oob_pairing.hpp>

#include <aster/base/sha256.hpp>
#include <aster/sync/json.hpp>
#include <aster/sync/tls_policy.hpp>

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>

namespace aster::sync {
namespace {

bool is_hex(std::string_view text, std::size_t length) noexcept {
    if (text.size() != length) return false;
    for (const char c : text) {
        if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) return false;
    }
    return true;
}

bool is_pin(std::string_view text) noexcept {
    return is_hex(text, kTlsPinHexLength);
}

bool is_nonce(std::string_view text) noexcept {
    return is_hex(text, kOobNonceHexLength);
}

bool valid_device_id(std::string_view text) noexcept {
    if (text.empty() || text.size() > 64u) return false;
    if (text == "." || text == "..") return false;
    for (const char c : text) {
        const bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                        (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.';
        if (!ok) return false;
    }
    return true;
}

bool valid_alias(std::string_view text) noexcept {
    if (text.empty() || text.size() > 128u) return false;
    for (const char raw_c : text) {
        const auto c = static_cast<unsigned char>(raw_c);
        if (c < 0x20u || c == 0x7fu) return false;
    }
    return true;
}

bool str_field(const Json& obj, std::string_view key, std::string* out) {
    const Json* value = obj.find(key);
    if (value == nullptr || value->type() != JsonType::Str) return false;
    *out = value->as_string();
    return true;
}

} // namespace

bool is_oob_code(std::string_view code) noexcept {
    if (code.size() != kOobCodeDigits) return false;
    for (const char c : code) {
        if (c < '0' || c > '9') return false;
    }
    return true;
}

std::string derive_oob_code(std::string_view spki_a, std::string_view spki_b,
                            std::string_view nonce) {
    if (!is_pin(spki_a) || !is_pin(spki_b) || !is_nonce(nonce)) return {};
    const std::string_view lo = spki_a <= spki_b ? spki_a : spki_b;
    const std::string_view hi = spki_a <= spki_b ? spki_b : spki_a;
    std::string input;
    input.reserve(32u + kTlsPinHexLength * 2u + kOobNonceHexLength);
    input += "aster-oob-code|";
    input += lo;
    input += '|';
    input += hi;
    input += '|';
    input += nonce;
    const std::string digest = base::sha256(input).hex();
    std::uint32_t value = 0u;
    for (std::size_t i = 0; i < 8u; ++i) {
        const char c = digest[i];
        const std::uint32_t nibble = static_cast<std::uint32_t>(
            c >= '0' && c <= '9' ? c - '0' : c - 'a' + 10);
        value = (value << 4) | nibble;
    }
    std::uint32_t digits = value % 1000000u;
    std::string code(kOobCodeDigits, '0');
    for (std::size_t i = kOobCodeDigits; i > 0u; --i) {
        code[i - 1u] = static_cast<char>('0' + (digits % 10u));
        digits /= 10u;
    }
    return code;
}

OobVerdict compare_oob_code(std::string_view local_code, std::string_view peer_code) noexcept {
    if (!is_oob_code(local_code) || !is_oob_code(peer_code)) return OobVerdict::Malformed;
    unsigned diff = 0u;
    for (std::size_t i = 0; i < kOobCodeDigits; ++i) {
        diff |= static_cast<unsigned>(static_cast<unsigned char>(local_code[i]) ^
                                      static_cast<unsigned char>(peer_code[i]));
    }
    return diff == 0u ? OobVerdict::Match : OobVerdict::Mismatch;
}

bool encode_oob_offer(const OobOffer& offer, std::string* out) {
    if (out == nullptr) return false;
    if (!valid_device_id(offer.device_id) || !valid_alias(offer.alias) ||
        !is_pin(offer.certificate_fingerprint) || !is_pin(offer.spki_pin) ||
        !is_nonce(offer.nonce)) {
        return false;
    }
    Json root = Json::object_value();
    root.set("magic", Json::string_value(std::string{kOobFrameMagic}));
    root.set("phase", Json::string_value("offer"));
    root.set("deviceId", Json::string_value(offer.device_id));
    root.set("alias", Json::string_value(offer.alias));
    root.set("certificateFingerprint", Json::string_value(offer.certificate_fingerprint));
    root.set("spkiPin", Json::string_value(offer.spki_pin));
    root.set("nonce", Json::string_value(offer.nonce));
    const std::string encoded = root.encode();
    if (encoded.size() > kOobMaxFrameBytes) return false;
    *out = encoded;
    return true;
}

OobVerdict decode_oob_offer(std::string_view frame, OobOffer* out) {
    if (out == nullptr || frame.empty() || frame.size() > kOobMaxFrameBytes) {
        return OobVerdict::Malformed;
    }
    const auto parsed = Json::parse(frame);
    if (!parsed || parsed->type() != JsonType::Object) return OobVerdict::Malformed;
    const Json& obj = *parsed;
    std::string magic;
    std::string phase;
    if (!str_field(obj, "magic", &magic) || magic != kOobFrameMagic ||
        !str_field(obj, "phase", &phase) || phase != "offer") {
        return OobVerdict::Malformed;
    }
    OobOffer offer;
    if (!str_field(obj, "deviceId", &offer.device_id) ||
        !str_field(obj, "alias", &offer.alias) ||
        !str_field(obj, "certificateFingerprint", &offer.certificate_fingerprint) ||
        !str_field(obj, "spkiPin", &offer.spki_pin) ||
        !str_field(obj, "nonce", &offer.nonce)) {
        return OobVerdict::Malformed;
    }
    if (!valid_device_id(offer.device_id) || !valid_alias(offer.alias) ||
        !is_pin(offer.certificate_fingerprint) || !is_pin(offer.spki_pin) ||
        !is_nonce(offer.nonce)) {
        return OobVerdict::Malformed;
    }
    *out = std::move(offer);
    return OobVerdict::Match;
}

bool encode_oob_confirm(std::string_view code, std::string* out) {
    if (out == nullptr || !is_oob_code(code)) return false;
    Json root = Json::object_value();
    root.set("magic", Json::string_value(std::string{kOobFrameMagic}));
    root.set("phase", Json::string_value("confirm"));
    root.set("code", Json::string_value(std::string{code}));
    const std::string encoded = root.encode();
    if (encoded.size() > kOobMaxFrameBytes) return false;
    *out = encoded;
    return true;
}

OobVerdict decode_oob_confirm(std::string_view frame, std::string* code) {
    if (code == nullptr || frame.empty() || frame.size() > kOobMaxFrameBytes) {
        return OobVerdict::Malformed;
    }
    const auto parsed = Json::parse(frame);
    if (!parsed || parsed->type() != JsonType::Object) return OobVerdict::Malformed;
    const Json& obj = *parsed;
    std::string magic;
    std::string phase;
    std::string value;
    if (!str_field(obj, "magic", &magic) || magic != kOobFrameMagic ||
        !str_field(obj, "phase", &phase) || phase != "confirm" ||
        !str_field(obj, "code", &value) || !is_oob_code(value)) {
        return OobVerdict::Malformed;
    }
    *code = std::move(value);
    return OobVerdict::Match;
}

OobPairingSession::OobPairingSession(std::string device_id, std::string alias,
                                     std::string certificate_fingerprint,
                                     std::string spki_pin, std::string nonce)
    : device_id_(std::move(device_id)),
      alias_(std::move(alias)),
      cert_fingerprint_(std::move(certificate_fingerprint)),
      spki_pin_(std::move(spki_pin)),
      nonce_(std::move(nonce)) {
    valid_ = valid_device_id(device_id_) && valid_alias(alias_) &&
             is_pin(cert_fingerprint_) && is_pin(spki_pin_) && is_nonce(nonce_);
}

std::string OobPairingSession::local_offer() const {
    if (!valid_) return {};
    OobOffer offer;
    offer.device_id = device_id_;
    offer.alias = alias_;
    offer.certificate_fingerprint = cert_fingerprint_;
    offer.spki_pin = spki_pin_;
    offer.nonce = nonce_;
    std::string frame;
    return encode_oob_offer(offer, &frame) ? frame : std::string{};
}

std::string OobPairingSession::expected_code(std::string_view peer_spki_pin) const {
    if (!valid_) return {};
    return derive_oob_code(spki_pin_, peer_spki_pin, nonce_);
}

OobVerdict OobPairingSession::accept_peer_offer(std::string_view frame, OobOffer* peer_out) {
    confirmed_peer_pin_.clear();
    if (!valid_) return OobVerdict::Malformed;
    OobOffer peer;
    const OobVerdict decoded = decode_oob_offer(frame, &peer);
    if (decoded != OobVerdict::Match) return decoded;
    if (peer.nonce != nonce_) return OobVerdict::NonceMismatch;
    if (peer.spki_pin == spki_pin_) return OobVerdict::SameIdentity;
    confirmed_peer_pin_ = peer.spki_pin;
    if (peer_out != nullptr) *peer_out = std::move(peer);
    return OobVerdict::Match;
}

OobVerdict OobPairingSession::confirm_numeric_code(std::string_view peer_displayed_code) const {
    if (!valid_ || confirmed_peer_pin_.empty()) return OobVerdict::Malformed;
    return compare_oob_code(expected_code(confirmed_peer_pin_), peer_displayed_code);
}

std::string oob_conformance_vector() {
    const std::string pin_a(64u, 'a');
    const std::string pin_b(64u, 'b');
    const std::string pin_c(64u, 'c');
    const std::string nonce(32u, 'a');
    const std::string code_ab = derive_oob_code(pin_a, pin_b, nonce);
    const std::string code_ba = derive_oob_code(pin_b, pin_a, nonce);

    OobOffer offer;
    offer.device_id = "dev-a";
    offer.alias = "Aster A";
    offer.certificate_fingerprint = pin_a;
    offer.spki_pin = pin_a;
    offer.nonce = nonce;
    std::string encoded;
    const bool round_trip = encode_oob_offer(offer, &encoded);
    OobOffer decoded;
    const OobVerdict decoded_verdict = decode_oob_offer(encoded, &decoded);

    std::string confirm_frame;
    const bool confirm_encoded = encode_oob_confirm(code_ab, &confirm_frame);
    std::string confirm_code;
    const OobVerdict confirm_decoded = decode_oob_confirm(confirm_frame, &confirm_code);

    OobPairingSession session("dev-a", "Aster A", pin_a, pin_a, nonce);
    OobOffer peer_offer;
    peer_offer.device_id = "dev-b";
    peer_offer.alias = "Aster B";
    peer_offer.certificate_fingerprint = pin_b;
    peer_offer.spki_pin = pin_b;
    peer_offer.nonce = nonce;
    std::string peer_frame;
    const bool peer_encoded = encode_oob_offer(peer_offer, &peer_frame);

    const OobVerdict confirm_before_offer = session.confirm_numeric_code(code_ab);
    OobOffer bad_nonce = peer_offer;
    bad_nonce.nonce = std::string(32u, 'f');
    std::string bad_nonce_frame;
    encode_oob_offer(bad_nonce, &bad_nonce_frame);
    const OobVerdict nonce_mismatch = session.accept_peer_offer(bad_nonce_frame, nullptr);
    const OobVerdict same_identity_verdict = session.accept_peer_offer(encoded, nullptr);
    OobOffer accepted;
    const OobVerdict accept_verdict = session.accept_peer_offer(peer_frame, &accepted);
    std::string wrong_confirm_frame;
    encode_oob_confirm(derive_oob_code(pin_a, pin_c, nonce), &wrong_confirm_frame);
    std::string wrong_confirm_code;
    decode_oob_confirm(wrong_confirm_frame, &wrong_confirm_code);
    const OobVerdict confirm_mismatch = session.confirm_numeric_code(wrong_confirm_code);

    Json verdicts = Json::array_value();
    for (const auto v : {OobVerdict::Match, OobVerdict::Mismatch, OobVerdict::Malformed,
                         OobVerdict::NonceMismatch, OobVerdict::SameIdentity,
                         OobVerdict::PinMismatch}) {
        verdicts.push(Json::string_value(std::string{oob_verdict_name(v)}));
    }

    Json checks = Json::object_value();
    checks.set("symmetricDerivation", Json::boolean_value(code_ab == code_ba));
    checks.set("sixDigits", Json::boolean_value(is_oob_code(code_ab) && code_ab.size() == 6u));
    checks.set("constantTimeMatch", Json::string_value(
        std::string{oob_verdict_name(compare_oob_code(code_ab, code_ba))}));
    checks.set("constantTimeMismatch", Json::string_value(
        std::string{oob_verdict_name(compare_oob_code(code_ab, "000000"))}));
    checks.set("malformedCode", Json::string_value(
        std::string{oob_verdict_name(compare_oob_code(code_ab, "12345x"))}));
    checks.set("offerRoundTrip", Json::boolean_value(round_trip && peer_encoded &&
                                                    decoded_verdict == OobVerdict::Match &&
                                                    decoded.spki_pin == pin_a));
    checks.set("confirmRoundTrip", Json::boolean_value(confirm_encoded &&
                                                      confirm_decoded == OobVerdict::Match &&
                                                      confirm_code == code_ab));
    checks.set("acceptPeer", Json::string_value(std::string{oob_verdict_name(accept_verdict)}));
    checks.set("nonceMismatch", Json::string_value(
        std::string{oob_verdict_name(nonce_mismatch)}));
    checks.set("sameIdentity", Json::string_value(
        std::string{oob_verdict_name(same_identity_verdict)}));
    checks.set("numericConfirm", Json::string_value(
        std::string{oob_verdict_name(session.confirm_numeric_code(code_ab))}));
    checks.set("numericMismatch", Json::string_value(
        std::string{oob_verdict_name(confirm_mismatch)}));
    checks.set("confirmBeforeOffer", Json::string_value(
        std::string{oob_verdict_name(confirm_before_offer)}));
    checks.set("confirmedPin", Json::string_value(session.confirmed_peer_pin()));

    Json root = Json::object_value();
    root.set("contractVersion", Json::string_value("1.0"));
    root.set("magic", Json::string_value(std::string{kOobFrameMagic}));
    root.set("codeDigits", Json::int_value(static_cast<std::int64_t>(kOobCodeDigits)));
    root.set("nonceHexLength", Json::int_value(static_cast<std::int64_t>(kOobNonceHexLength)));
    root.set("maxFrameBytes", Json::int_value(static_cast<std::int64_t>(kOobMaxFrameBytes)));
    root.set("rfcommChannel", Json::int_value(static_cast<std::int64_t>(kRfcommDefaultChannel)));
    root.set("transport", Json::string_value("bluetooth-classic-rfcomm-oob"));
    root.set("bulkTransfer", Json::boolean_value(false));
    root.set("checks", std::move(checks));
    root.set("verdicts", std::move(verdicts));
    const std::string encoded_vector = root.encode();
    return encoded_vector + "\n" +
           base::sha256(encoded_vector).hex();
}

} // namespace aster::sync
