#include "test_framework.hpp"

#include <aster/base/sha256.hpp>
#include <aster/sync/json.hpp>
#include <aster/sync/oob_pairing.hpp>
#include <aster/sync/tls_policy.hpp>

#include <string>
#include <string_view>

using namespace aster;

namespace {

std::string pin_of(char c) {
    return std::string(sync::kTlsPinHexLength, c);
}

std::string nonce_of(char c) {
    return std::string(sync::kOobNonceHexLength, c);
}

sync::OobOffer make_offer(std::string_view device_id, std::string_view alias,
                          std::string_view fingerprint, std::string_view pin,
                          std::string_view nonce) {
    sync::OobOffer offer;
    offer.device_id = std::string{device_id};
    offer.alias = std::string{alias};
    offer.certificate_fingerprint = std::string{fingerprint};
    offer.spki_pin = std::string{pin};
    offer.nonce = std::string{nonce};
    return offer;
}

void test_code_derivation() {
    const std::string pin_a = pin_of('a');
    const std::string pin_b = pin_of('b');
    const std::string nonce = nonce_of('a');
    const std::string code_ab = sync::derive_oob_code(pin_a, pin_b, nonce);
    const std::string code_ba = sync::derive_oob_code(pin_b, pin_a, nonce);
    ASTER_CHECK(code_ab.size() == sync::kOobCodeDigits);
    ASTER_CHECK(sync::is_oob_code(code_ab));
    ASTER_CHECK(code_ab == code_ba);
    ASTER_CHECK(sync::derive_oob_code(pin_a, pin_b, nonce) == code_ab);

    // 任意输入非法时返回空串，绝不产生可显示的比对码。
    ASTER_CHECK(sync::derive_oob_code("short", pin_b, nonce).empty());
    ASTER_CHECK(sync::derive_oob_code(pin_a, std::string(64u, 'A'), nonce).empty());
    ASTER_CHECK(sync::derive_oob_code(pin_a, pin_b, "bad").empty());
    ASTER_CHECK(!sync::is_oob_code("12345"));
    ASTER_CHECK(!sync::is_oob_code("1234567"));
    ASTER_CHECK(!sync::is_oob_code("12345x"));
    ASTER_CHECK(!sync::is_oob_code(" 12345"));
    ASTER_CHECK(sync::is_oob_code("000000"));
    ASTER_CHECK(sync::is_oob_code("999999"));

    // 不同 nonce / 不同公钥集合应派生不同比对码（防重放、防 MITM）。
    ASTER_CHECK(code_ab != sync::derive_oob_code(pin_a, pin_b, nonce_of('b')));
    ASTER_CHECK(code_ab != sync::derive_oob_code(pin_a, pin_of('c'), nonce));
}

void test_constant_time_compare() {
    ASTER_CHECK(sync::compare_oob_code("123456", "123456") == sync::OobVerdict::Match);
    ASTER_CHECK(sync::compare_oob_code("123456", "123457") == sync::OobVerdict::Mismatch);
    ASTER_CHECK(sync::compare_oob_code("123456", "000000") == sync::OobVerdict::Mismatch);
    ASTER_CHECK(sync::compare_oob_code("123456", "12345x") == sync::OobVerdict::Malformed);
    ASTER_CHECK(sync::compare_oob_code("12345", "123456") == sync::OobVerdict::Malformed);
    ASTER_CHECK(sync::oob_verdict_name(sync::OobVerdict::Match) == "match");
    ASTER_CHECK(sync::oob_verdict_name(sync::OobVerdict::Mismatch) == "mismatch");
    ASTER_CHECK(sync::oob_verdict_name(sync::OobVerdict::Malformed) == "malformed");
    ASTER_CHECK(sync::oob_verdict_name(sync::OobVerdict::NonceMismatch) == "nonce-mismatch");
    ASTER_CHECK(sync::oob_verdict_name(sync::OobVerdict::SameIdentity) == "same-identity");
    ASTER_CHECK(sync::oob_verdict_name(sync::OobVerdict::PinMismatch) == "pin-mismatch");
}

void test_offer_and_confirm_codec() {
    const std::string pin_a = pin_of('a');
    const std::string nonce = nonce_of('a');
    const auto offer = make_offer("dev-a", "Aster A", pin_a, pin_a, nonce);
    std::string frame;
    ASTER_CHECK(sync::encode_oob_offer(offer, &frame));
    ASTER_CHECK(frame.size() <= sync::kOobMaxFrameBytes);

    sync::OobOffer decoded;
    ASTER_CHECK(sync::decode_oob_offer(frame, &decoded) == sync::OobVerdict::Match);
    ASTER_CHECK(decoded.device_id == "dev-a");
    ASTER_CHECK(decoded.alias == "Aster A");
    ASTER_CHECK(decoded.certificate_fingerprint == pin_a);
    ASTER_CHECK(decoded.spki_pin == pin_a);
    ASTER_CHECK(decoded.nonce == nonce);

    // 确认帧不能伪装成 offer，反之亦然。
    std::string confirm_frame;
    ASTER_CHECK(sync::encode_oob_confirm("123456", &confirm_frame));
    ASTER_CHECK(sync::decode_oob_offer(confirm_frame, &decoded) == sync::OobVerdict::Malformed);
    ASTER_CHECK(sync::decode_oob_confirm(frame, nullptr) == sync::OobVerdict::Malformed);
    std::string code;
    ASTER_CHECK(sync::decode_oob_confirm(confirm_frame, &code) == sync::OobVerdict::Match);
    ASTER_CHECK(code == "123456");
    ASTER_CHECK(!sync::encode_oob_confirm("12345x", &confirm_frame));

    // 畸形帧一律拒绝。
    ASTER_CHECK(sync::decode_oob_offer("", &decoded) == sync::OobVerdict::Malformed);
    ASTER_CHECK(sync::decode_oob_offer("not json", &decoded) == sync::OobVerdict::Malformed);
    ASTER_CHECK(sync::decode_oob_offer(std::string(sync::kOobMaxFrameBytes + 1u, 'x'),
                                       &decoded) == sync::OobVerdict::Malformed);
    auto bad = offer;
    bad.spki_pin = "not-a-pin";
    ASTER_CHECK(!sync::encode_oob_offer(bad, &frame));
    bad = offer;
    bad.device_id = "../escape";
    ASTER_CHECK(!sync::encode_oob_offer(bad, &frame));
}

void test_pairing_session() {
    const std::string pin_a = pin_of('a');
    const std::string pin_b = pin_of('b');
    const std::string pin_c = pin_of('c');
    const std::string nonce = nonce_of('a');
    sync::OobPairingSession session("dev-a", "Aster A", pin_a, pin_a, nonce);
    ASTER_CHECK(session.valid());
    ASTER_CHECK(session.nonce() == nonce);
    ASTER_CHECK(session.spki_pin() == pin_a);
    ASTER_CHECK(session.confirm_numeric_code("123456") == sync::OobVerdict::Malformed);
    ASTER_CHECK(session.confirmed_peer_pin().empty());
    ASTER_CHECK(!session.local_offer().empty());

    // 非法身份不产生有效帧。
    sync::OobPairingSession invalid("bad/id", "Aster", pin_a, pin_a, nonce);
    ASTER_CHECK(!invalid.valid());
    ASTER_CHECK(invalid.local_offer().empty());
    ASTER_CHECK(invalid.accept_peer_offer("{}", nullptr) == sync::OobVerdict::Malformed);

    std::string local_frame;
    ASTER_CHECK(sync::encode_oob_offer(make_offer("dev-a", "Aster A", pin_a, pin_a, nonce),
                                       &local_frame));
    std::string peer_frame;
    ASTER_CHECK(sync::encode_oob_offer(make_offer("dev-b", "Aster B", pin_b, pin_b, nonce),
                                       &peer_frame));
    sync::OobOffer peer;
    ASTER_CHECK(session.accept_peer_offer(peer_frame, &peer) == sync::OobVerdict::Match);
    ASTER_CHECK(peer.device_id == "dev-b" && peer.spki_pin == pin_b);
    ASTER_CHECK(session.confirmed_peer_pin() == pin_b);
    const std::string expected = session.expected_code(pin_b);
    ASTER_CHECK(expected == session.expected_code(pin_b));
    ASTER_CHECK(session.confirm_numeric_code(expected) == sync::OobVerdict::Match);
    ASTER_CHECK(session.confirm_numeric_code(sync::derive_oob_code(pin_a, pin_c, nonce)) ==
                sync::OobVerdict::Mismatch);
    ASTER_CHECK(session.confirm_numeric_code("bad") == sync::OobVerdict::Malformed);

    // 重放 / 身份混淆一律拒绝，并清除已确认状态。
    std::string frame;
    auto wrong_nonce = make_offer("dev-b", "Aster B", pin_b, pin_b, nonce_of('f'));
    ASTER_CHECK(sync::encode_oob_offer(wrong_nonce, &frame));
    ASTER_CHECK(session.accept_peer_offer(frame, nullptr) == sync::OobVerdict::NonceMismatch);
    ASTER_CHECK(session.confirmed_peer_pin().empty());
    ASTER_CHECK(session.confirm_numeric_code(expected) == sync::OobVerdict::Malformed);

    auto same_identity = make_offer("dev-a", "Aster A", pin_a, pin_a, nonce);
    ASTER_CHECK(sync::encode_oob_offer(same_identity, &frame));
    ASTER_CHECK(session.accept_peer_offer(frame, nullptr) == sync::OobVerdict::SameIdentity);
}

void test_conformance_vector() {
    const std::string vector = sync::oob_conformance_vector();
    const std::size_t split = vector.find('\n');
    ASTER_CHECK(split != std::string::npos);
    if (split == std::string::npos) return;
    const std::string json = vector.substr(0, split);
    const std::string digest = vector.substr(split + 1);
    ASTER_CHECK(digest.size() == 64u);
    ASTER_CHECK(digest == base::sha256(std::string_view{json}).hex());
    ASTER_CHECK(vector == sync::oob_conformance_vector());

    const auto root = sync::Json::parse(json);
    ASTER_CHECK(root.has_value());
    if (!root) return;
    const auto* magic = root->find("magic");
    ASTER_CHECK(magic != nullptr && magic->as_string() == "ASTER-OOB1");
    const auto* digits = root->find("codeDigits");
    ASTER_CHECK(digits != nullptr && digits->as_int() == 6);
    const auto* bulk = root->find("bulkTransfer");
    ASTER_CHECK(bulk != nullptr && bulk->type() == sync::JsonType::Bool && !bulk->as_bool());
    const auto* channel = root->find("rfcommChannel");
    ASTER_CHECK(channel != nullptr && channel->as_int() == 12);
    const auto* checks = root->find("checks");
    ASTER_CHECK(checks != nullptr && checks->type() == sync::JsonType::Object);
    if (checks != nullptr) {
        const auto* sym = checks->find("symmetricDerivation");
        ASTER_CHECK(sym != nullptr && sym->as_bool());
        const auto* offer = checks->find("offerRoundTrip");
        ASTER_CHECK(offer != nullptr && offer->as_bool());
        const auto* confirm_rt = checks->find("confirmRoundTrip");
        ASTER_CHECK(confirm_rt != nullptr && confirm_rt->as_bool());
        const auto* accept = checks->find("acceptPeer");
        ASTER_CHECK(accept != nullptr && accept->as_string() == "match");
        const auto* nonce = checks->find("nonceMismatch");
        ASTER_CHECK(nonce != nullptr && nonce->as_string() == "nonce-mismatch");
        const auto* same = checks->find("sameIdentity");
        ASTER_CHECK(same != nullptr && same->as_string() == "same-identity");
        const auto* confirm = checks->find("numericConfirm");
        ASTER_CHECK(confirm != nullptr && confirm->as_string() == "match");
        const auto* mismatch = checks->find("numericMismatch");
        ASTER_CHECK(mismatch != nullptr && mismatch->as_string() == "mismatch");
        const auto* before = checks->find("confirmBeforeOffer");
        ASTER_CHECK(before != nullptr && before->as_string() == "malformed");
        const auto* confirmed_pin = checks->find("confirmedPin");
        ASTER_CHECK(confirmed_pin != nullptr && confirmed_pin->as_string() == pin_of('b'));
    }
}

} // namespace

void register_oob_pairing_tests() {
    ASTER_CASE("sync S1: Bluetooth OOB 6-digit derivation and comparison", test_code_derivation);
    ASTER_CASE("sync S1: Bluetooth OOB constant-time verdicts", test_constant_time_compare);
    ASTER_CASE("sync S1: Bluetooth OOB offer/confirm codec", test_offer_and_confirm_codec);
    ASTER_CASE("sync S1: Bluetooth OOB pairing session state machine", test_pairing_session);
    ASTER_CASE("sync S1: Bluetooth OOB conformance vector is deterministic",
               test_conformance_vector);
}
