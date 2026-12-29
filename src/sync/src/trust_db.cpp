#include <aster/sync/trust_db.hpp>

#include <aster/base/sha256.hpp>
#include <aster/sync/json.hpp>
#include <aster/sync/tls_policy.hpp>

#include <filesystem>
#include <fstream>
#include <iterator>
#include <optional>
#include <system_error>
#include <utility>

namespace aster::sync {
namespace {

using base::Error;
using base::ErrorCode;
using base::Result;

namespace fs = std::filesystem;

constexpr std::int64_t kTrustSchema = 1;

std::string sha256_hex(std::string_view text) {
    return base::sha256(reinterpret_cast<const std::uint8_t*>(text.data()), text.size()).hex();
}

bool is_hex64(std::string_view text) noexcept {
    if (text.size() != 64u) return false;
    for (const char c : text) {
        if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) return false;
    }
    return true;
}

Result<void> write_atomic(const fs::path& target, std::string_view text) {
    std::error_code ec;
    if (!target.parent_path().empty()) {
        fs::create_directories(target.parent_path(), ec);
        if (ec) return Error::make(ErrorCode::Internal, "cannot create trust database directory");
    }
    fs::path tmp = target;
    tmp += ".aster-tmp";
    {
        std::ofstream out{tmp, std::ios::binary | std::ios::trunc};
        if (!out) return Error::make(ErrorCode::Internal, "cannot open trust temp file");
        out.write(text.data(), static_cast<std::streamsize>(text.size()));
        out.flush();
        if (!out.good()) {
            out.close();
            std::error_code ignored;
            fs::remove(tmp, ignored);
            return Error::make(ErrorCode::Internal, "cannot write trust temp file");
        }
    }
    fs::rename(tmp, target, ec);
    if (ec) {
        std::error_code ignored;
        fs::remove(target, ignored);
        ec.clear();
        fs::rename(tmp, target, ec);
    }
    if (ec) {
        std::error_code ignored;
        fs::remove(tmp, ignored);
        return Error::make(ErrorCode::Internal, "cannot replace trust database");
    }
    return {};
}

bool read_text(const fs::path& path, std::string& out) {
    std::ifstream in{path, std::ios::binary};
    if (!in) return false;
    out.assign(std::istreambuf_iterator<char>{in}, std::istreambuf_iterator<char>{});
    return in.good() || in.eof();
}

std::optional<std::string> str_field(const Json& object, std::string_view key) {
    const Json* node = object.find(key);
    if (node == nullptr || node->type() != JsonType::Str) return std::nullopt;
    return node->as_string();
}

std::optional<bool> bool_field(const Json& object, std::string_view key) {
    const Json* node = object.find(key);
    if (node == nullptr || node->type() != JsonType::Bool) return std::nullopt;
    return node->as_bool();
}

std::optional<std::int64_t> int_field(const Json& object, std::string_view key) {
    const Json* node = object.find(key);
    if (node == nullptr || node->type() != JsonType::Int || node->as_int() < 0) {
        return std::nullopt;
    }
    return node->as_int();
}

Json encode_invitation(const Invitation& inv) {
    Json j = Json::object_value();
    j.set("consumed", Json::boolean_value(inv.consumed));
    j.set("expiresAtMs", Json::int_value(static_cast<std::int64_t>(inv.expires_at_ms)));
    j.set("localConfirmed", Json::boolean_value(inv.local_confirmed));
    j.set("peerFingerprint", Json::string_value(inv.peer_fingerprint));
    j.set("pinAttempts", Json::int_value(static_cast<std::int64_t>(inv.pin_attempts)));
    j.set("pinHash", Json::string_value(inv.pin_hash));
    j.set("pinPassed", Json::boolean_value(inv.pin_passed));
    j.set("pskHash", Json::string_value(inv.psk_hash));
    j.set("remoteConfirmed", Json::boolean_value(inv.remote_confirmed));
    j.set("roomId", Json::string_value(inv.room_id));
    return j;
}

std::optional<Invitation> decode_invitation(const Json& node) {
    if (node.type() != JsonType::Object) return std::nullopt;
    const auto room = str_field(node, "roomId");
    const auto peer = str_field(node, "peerFingerprint");
    const auto pin_hash = str_field(node, "pinHash");
    const auto psk_hash = str_field(node, "pskHash");
    const auto expires = int_field(node, "expiresAtMs");
    const auto attempts = int_field(node, "pinAttempts");
    const auto consumed = bool_field(node, "consumed");
    const auto local = bool_field(node, "localConfirmed");
    const auto remote = bool_field(node, "remoteConfirmed");
    const auto passed = bool_field(node, "pinPassed");
    if (!room || room->empty() || !peer || peer->empty() || !pin_hash ||
        !is_hex64(*pin_hash) || !psk_hash || !is_hex64(*psk_hash) || !expires ||
        !attempts || *attempts > kPinMaxAttempts || !consumed || !local || !remote || !passed) {
        return std::nullopt;
    }
    Invitation inv;
    inv.room_id = *room;
    inv.peer_fingerprint = *peer;
    inv.pin_hash = *pin_hash;
    inv.psk_hash = *psk_hash;
    inv.expires_at_ms = static_cast<std::uint64_t>(*expires);
    inv.pin_attempts = static_cast<std::uint32_t>(*attempts);
    inv.consumed = *consumed;
    inv.local_confirmed = *local;
    inv.remote_confirmed = *remote;
    inv.pin_passed = *passed;
    return inv;
}

Json encode_trust_entry(const TrustEntry& entry) {
    Json scope = Json::array_value();
    for (const auto& item : entry.sync_scope) scope.push(Json::string_value(item));
    Json j = Json::object_value();
    j.set("fingerprint", Json::string_value(entry.fingerprint));
    j.set("pinnedKeyHash", Json::string_value(entry.pinned_key_hash));
    j.set("pairId", Json::string_value(entry.pair_id));
    j.set("state", Json::string_value(entry.state == TrustState::Active ? "active" : "revoked"));
    j.set("syncScope", std::move(scope));
    return j;
}

std::optional<TrustEntry> decode_trust_entry(const Json& node) {
    if (node.type() != JsonType::Object) return std::nullopt;
    const auto fingerprint = str_field(node, "fingerprint");
    const auto key_hash = str_field(node, "pinnedKeyHash");
    const auto pair_id = str_field(node, "pairId");
    const auto state = str_field(node, "state");
    const auto* scope = node.find("syncScope");
    if (!fingerprint || fingerprint->empty() || !key_hash || !is_hex64(*key_hash) ||
        !pair_id || !state || scope == nullptr || scope->type() != JsonType::Array) {
        return std::nullopt;
    }
    TrustEntry entry;
    entry.fingerprint = *fingerprint;
    entry.pinned_key_hash = *key_hash;
    entry.pair_id = *pair_id;
    if (*state == "active") {
        entry.state = TrustState::Active;
    } else if (*state == "revoked") {
        entry.state = TrustState::Revoked;
    } else {
        return std::nullopt;
    }
    for (const auto& item : scope->as_array()) {
        if (item.type() != JsonType::Str) return std::nullopt;
        entry.sync_scope.push_back(item.as_string());
    }
    return entry;
}

} // namespace

TrustDatabase::TrustDatabase(std::string path) : path_(std::move(path)) {}

Result<void> TrustDatabase::load() {
    std::string text;
    if (!read_text(path_, text)) {
        if (fs::exists(path_)) {
            return Error::make(ErrorCode::Internal, "cannot read trust.db");
        }
        identity_ = {};
        store_.restore({}, {});
        return {};
    }
    auto root = Json::parse(text);
    if (!root || root->type() != JsonType::Object) {
        return Error::make(ErrorCode::CorruptData, "trust.db is not a JSON object");
    }
    const auto* schema = root->find("schema");
    if (schema == nullptr || schema->type() != JsonType::Int || schema->as_int() != kTrustSchema) {
        return Error::make(ErrorCode::CorruptData, "unsupported trust.db schema");
    }
    const auto* device = root->find("device");
    if (device == nullptr || device->type() != JsonType::Object) {
        return Error::make(ErrorCode::CorruptData, "trust.db device identity missing");
    }
    const auto device_id = str_field(*device, "deviceId");
    const auto alias = str_field(*device, "alias");
    const auto fingerprint = str_field(*device, "fingerprint");
    const auto key_hash = str_field(*device, "keyHash");
    // 兼容 ADR-017 之前的 trust.db：缺省 keySource 视为占位身份。
    const auto key_source = str_field(*device, "keySource").value_or("placeholder");
    if (!device_id || device_id->empty() || !alias || !fingerprint ||
        !is_hex64(*fingerprint) || !key_hash || !is_hex64(*key_hash) ||
        (key_source != "placeholder" && key_source != "tls-spki")) {
        return Error::make(ErrorCode::CorruptData, "invalid trust.db device identity");
    }
    const auto* invitations = root->find("invitations");
    const auto* trusted = root->find("trusted");
    if (invitations == nullptr || invitations->type() != JsonType::Array ||
        trusted == nullptr || trusted->type() != JsonType::Array) {
        return Error::make(ErrorCode::CorruptData, "trust.db collections missing");
    }
    std::vector<Invitation> restored_invitations;
    for (const auto& item : invitations->as_array()) {
        auto inv = decode_invitation(item);
        if (!inv) return Error::make(ErrorCode::CorruptData, "invalid trust.db invitation");
        restored_invitations.push_back(std::move(*inv));
    }
    std::vector<TrustEntry> restored_trusted;
    for (const auto& item : trusted->as_array()) {
        auto entry = decode_trust_entry(item);
        if (!entry) return Error::make(ErrorCode::CorruptData, "invalid trust.db trusted entry");
        restored_trusted.push_back(std::move(*entry));
    }
    if (!store_.restore(std::move(restored_invitations), std::move(restored_trusted))) {
        return Error::make(ErrorCode::CorruptData, "duplicate trust.db entries");
    }
    identity_.device_id = *device_id;
    identity_.alias = *alias;
    identity_.fingerprint = *fingerprint;
    identity_.key_hash = *key_hash;
    identity_.key_source = key_source;
    return {};
}

Result<void> TrustDatabase::save() const {
    if (identity_.device_id.empty()) {
        return Error::make(ErrorCode::InvalidArgument, "device identity not initialized");
    }
    Json device = Json::object_value();
    device.set("alias", Json::string_value(identity_.alias));
    device.set("deviceId", Json::string_value(identity_.device_id));
    device.set("fingerprint", Json::string_value(identity_.fingerprint));
    device.set("keyHash", Json::string_value(identity_.key_hash));
    device.set("keySource", Json::string_value(identity_.key_source));

    Json invitations = Json::array_value();
    for (const auto& inv : store_.invitations()) invitations.push(encode_invitation(inv));
    Json trusted = Json::array_value();
    for (const auto& entry : store_.trusted_entries()) trusted.push(encode_trust_entry(entry));

    Json root = Json::object_value();
    root.set("device", std::move(device));
    root.set("invitations", std::move(invitations));
    root.set("schema", Json::int_value(kTrustSchema));
    root.set("trusted", std::move(trusted));
    return write_atomic(path_, root.encode());
}

Result<LocalIdentity> TrustDatabase::create_identity(std::string device_id, std::string alias) {
    if (device_id.empty() || alias.empty()) {
        return Error::make(ErrorCode::InvalidArgument, "device_id and alias must not be empty");
    }
    if (has_identity() && identity_.device_id != device_id) {
        return Error::make(ErrorCode::AlreadyExists,
                           "trust.db is already bound to a different device identity");
    }
    // 已绑定真实 TLS 身份时不得回退为占位摘要，否则可借 trust-init 覆盖设备公钥。
    if (is_tls_bound()) {
        identity_.alias = std::move(alias);
        const auto saved = save();
        if (!saved) return saved.error();
        return identity_;
    }
    identity_.device_id = device_id;
    identity_.alias = std::move(alias);
    identity_.fingerprint = sha256_hex("aster-device-fingerprint:" + identity_.device_id);
    identity_.key_hash = sha256_hex("aster-device-key:" + identity_.device_id);
    identity_.key_source = "placeholder";
    const auto saved = save();
    if (!saved) return saved.error();
    return identity_;
}

Result<LocalIdentity> TrustDatabase::bind_tls_identity(std::string_view fingerprint,
                                                       std::string_view public_key_hash,
                                                       std::string_view alias) {
    if (!has_identity()) {
        return Error::make(ErrorCode::InvalidArgument, "device identity not initialized");
    }
    if (!is_hex64(fingerprint) || !is_hex64(public_key_hash)) {
        return Error::make(ErrorCode::InvalidArgument,
                           "TLS identity requires 64-hex fingerprint and SPKI pin");
    }
    if (is_tls_bound() && (identity_.fingerprint != fingerprint ||
                           identity_.key_hash != public_key_hash)) {
        return Error::make(ErrorCode::AlreadyExists,
                           "trust.db is already bound to a different TLS identity");
    }
    identity_.fingerprint = std::string{fingerprint};
    identity_.key_hash = std::string{public_key_hash};
    identity_.key_source = "tls-spki";
    if (!alias.empty()) identity_.alias = std::string{alias};
    const auto saved = save();
    if (!saved) return saved.error();
    return identity_;
}

Result<TrustEntry> TrustDatabase::record_tofu_peer(std::string_view fingerprint,
                                                   std::string_view pinned_key_hash,
                                                   std::uint64_t now_ms) {
    (void)now_ms;
    if (!has_identity()) {
        return Error::make(ErrorCode::InvalidArgument, "device identity not initialized");
    }
    if (!is_hex64(fingerprint) || !is_hex64(pinned_key_hash)) {
        return Error::make(ErrorCode::InvalidArgument,
                           "TOFU peer requires 64-hex fingerprint and SPKI pin");
    }
    // 同一公钥已绑定其他设备、已被撤销，或同一设备换了密钥，都不得静默覆盖。
    for (const auto& entry : store_.trusted_entries()) {
        if (entry.pinned_key_hash == pinned_key_hash) {
            if (entry.state == TrustState::Revoked) {
                return Error::make(ErrorCode::AlreadyExists,
                                   "peer SPKI pin has been revoked");
            }
            if (entry.fingerprint == fingerprint) return entry;   // TOFU 幂等
            return Error::make(ErrorCode::AlreadyExists,
                               "peer SPKI pin is already bound to another device");
        }
        if (entry.fingerprint == fingerprint && entry.state == TrustState::Active) {
            return Error::make(ErrorCode::AlreadyExists,
                               "trusted peer changed its key; re-pair explicitly");
        }
    }
    TrustEntry entry;
    entry.fingerprint = std::string{fingerprint};
    entry.pinned_key_hash = std::string{pinned_key_hash};
    entry.pair_id = "tofu:" + std::string{pinned_key_hash.substr(0, 16)};
    entry.state = TrustState::Active;
    entry.sync_scope = {"documents", "preferences"};
    if (!store_.trust_peer(entry)) {
        return Error::make(ErrorCode::AlreadyExists, "cannot persist TOFU peer");
    }
    const auto saved = save();
    if (!saved) return saved.error();
    return entry;
}

Result<bool> TrustDatabase::create_invitation(std::string room_id, std::string peer_fingerprint,
                                              std::string pin, std::uint64_t now_ms) {
    if (!has_identity()) {
        return Error::make(ErrorCode::InvalidArgument, "device identity not initialized");
    }
    // PSK 摘要同样只用于占位与持久化；明文 PSK 不会落盘。
    const std::string psk_digest = sha256_hex("aster-psk:" + room_id);
    if (!store_.create_invitation(std::move(room_id), psk_digest,
                                  std::move(peer_fingerprint), std::move(pin), now_ms)) {
        return false;
    }
    const auto saved = save();
    if (!saved) return saved.error();
    return true;
}

Result<PinResult> TrustDatabase::verify_pin(std::string_view room_id, std::string_view pin,
                                            std::uint64_t now_ms) {
    if (!has_identity()) {
        return Error::make(ErrorCode::InvalidArgument, "device identity not initialized");
    }
    const PinResult result = store_.verify_pin(room_id, pin, now_ms);
    if (result == PinResult::Ok || result == PinResult::WrongPin ||
        result == PinResult::TooManyAttempts) {
        const auto saved = save();
        if (!saved) return saved.error();
    }
    return result;
}

Result<bool> TrustDatabase::confirm_local(std::string_view room_id, std::uint64_t now_ms) {
    if (!store_.confirm_local(room_id, now_ms)) return false;
    const auto saved = save();
    if (!saved) return saved.error();
    return true;
}

Result<bool> TrustDatabase::confirm_remote(std::string_view room_id, std::uint64_t now_ms) {
    if (!store_.confirm_remote(room_id, now_ms)) return false;
    const auto saved = save();
    if (!saved) return saved.error();
    return true;
}

Result<TrustEntry> TrustDatabase::activate(std::string_view room_id,
                                           std::string_view pinned_key_hash,
                                           std::uint64_t now_ms) {
    const auto entry = store_.activate(room_id, pinned_key_hash, now_ms);
    if (!entry) return Error::make(ErrorCode::InvalidArgument, "invitation cannot be activated");
    const auto saved = save();
    if (!saved) return saved.error();
    return *entry;
}

Result<bool> TrustDatabase::revoke(std::string_view fingerprint) {
    if (!store_.revoke(fingerprint)) return false;
    const auto saved = save();
    if (!saved) return saved.error();
    return true;
}

KeyCheck TrustDatabase::verify_key(std::string_view fingerprint,
                                   std::string_view presented_key_hash) const noexcept {
    return store_.verify_key(fingerprint, presented_key_hash);
}

bool TrustDatabase::is_active(std::string_view fingerprint) const noexcept {
    return store_.is_active(fingerprint);
}

std::vector<TrustEntry> TrustDatabase::trusted_entries() const {
    return store_.trusted_entries();
}

std::vector<std::string> TrustDatabase::trusted_pins() const {
    std::vector<std::string> out;
    for (const auto& entry : store_.trusted_entries()) {
        if (entry.state == TrustState::Active) out.push_back(entry.pinned_key_hash);
    }
    return out;
}

std::vector<std::string> TrustDatabase::revoked_pins() const {
    std::vector<std::string> out;
    for (const auto& entry : store_.trusted_entries()) {
        if (entry.state == TrustState::Revoked) out.push_back(entry.pinned_key_hash);
    }
    return out;
}

std::vector<Invitation> TrustDatabase::pending_invitations() const {
    std::vector<Invitation> out;
    for (auto& inv : store_.invitations()) {
        if (!inv.consumed) out.push_back(std::move(inv));
    }
    return out;
}

std::size_t TrustDatabase::purge_expired(std::uint64_t now_ms) {
    const auto before = store_.invitations();
    std::vector<Invitation> kept;
    std::size_t purged = 0;
    for (auto& inv : before) {
        if (inv.consumed || now_ms >= inv.expires_at_ms) {
            ++purged;
        } else {
            kept.push_back(std::move(inv));
        }
    }
    if (purged == 0) return 0;
    (void)store_.restore(std::move(kept), store_.trusted_entries());
    (void)save();
    return purged;
}

} // namespace aster::sync
