#include <aster/sync/protocol.hpp>

#include <aster/base/sha256.hpp>
#include <aster/sync/identity.hpp>
#include <aster/sync/json.hpp>
#include <aster/sync/session.hpp>

#include <utility>

namespace aster::sync {
namespace {

std::string encode_string_array(const std::vector<std::string>& values) {
    Json arr = Json::array_value();
    for (const auto& v : values) arr.push(Json::string_value(v));
    return arr.encode();
}

std::optional<std::vector<std::string>> decode_string_array(const Json* node) {
    if (node == nullptr || node->type() != JsonType::Array) return std::nullopt;
    std::vector<std::string> out;
    for (const auto& item : node->as_array()) {
        if (item.type() != JsonType::Str) return std::nullopt;
        out.push_back(item.as_string());
    }
    return out;
}

} // namespace

std::string DeviceInfo::encode() const {
    Json j = Json::object_value();
    j.set("alias", Json::string_value(alias));
    j.set("announce", Json::boolean_value(announce));
    j.set("deviceType", Json::string_value(device_type));
    j.set("download", Json::boolean_value(download));
    j.set("fingerprint", Json::string_value(fingerprint));
    j.set("port", Json::int_value(static_cast<std::int64_t>(port)));
    j.set("protocol", Json::string_value(protocol));
    j.set("version", Json::string_value(version));
    return j.encode();
}

std::optional<DeviceInfo> DeviceInfo::decode(std::string_view text) {
    auto root = Json::parse(text);
    if (!root || root->type() != JsonType::Object) return std::nullopt;
    DeviceInfo d;
    const auto* alias = root->find("alias");
    const auto* version = root->find("version");
    const auto* fp = root->find("fingerprint");
    const auto* port = root->find("port");
    const auto* proto = root->find("protocol");
    if (alias == nullptr || alias->type() != JsonType::Str || version == nullptr ||
        version->type() != JsonType::Str || fp == nullptr || fp->type() != JsonType::Str ||
        port == nullptr || port->type() != JsonType::Int || proto == nullptr ||
        proto->type() != JsonType::Str) {
        return std::nullopt;
    }
    d.alias = alias->as_string();
    d.version = version->as_string();
    d.fingerprint = fp->as_string();
    d.port = static_cast<std::uint16_t>(port->as_int());
    d.protocol = proto->as_string();
    if (const auto* dt = root->find("deviceType"); dt != nullptr && dt->type() == JsonType::Str) {
        d.device_type = dt->as_string();
    }
    if (const auto* a = root->find("announce"); a != nullptr && a->type() == JsonType::Bool) {
        d.announce = a->as_bool();
    }
    if (const auto* dl = root->find("download"); dl != nullptr && dl->type() == JsonType::Bool) {
        d.download = dl->as_bool();
    }
    if (d.version != kProtocolVersion) return std::nullopt;
    return d;
}

std::string InfoResponse::encode() const {
    Json j = Json::object_value();
    j.set("alias", Json::string_value(alias));
    j.set("deviceType", Json::string_value(device_type));
    j.set("download", Json::boolean_value(download));
    j.set("fingerprint", Json::string_value(fingerprint));
    j.set("version", Json::string_value(version));
    return j.encode();
}

std::optional<InfoResponse> InfoResponse::decode(std::string_view text) {
    auto root = Json::parse(text);
    if (!root || root->type() != JsonType::Object) return std::nullopt;
    const auto* alias = root->find("alias");
    const auto* fp = root->find("fingerprint");
    const auto* version = root->find("version");
    if (alias == nullptr || fp == nullptr || version == nullptr ||
        alias->type() != JsonType::Str || fp->type() != JsonType::Str ||
        version->type() != JsonType::Str || version->as_string() != kProtocolVersion) {
        return std::nullopt;
    }
    InfoResponse r;
    r.alias = alias->as_string();
    r.fingerprint = fp->as_string();
    r.version = version->as_string();
    if (const auto* dt = root->find("deviceType"); dt != nullptr && dt->type() == JsonType::Str) {
        r.device_type = dt->as_string();
    }
    if (const auto* dl = root->find("download"); dl != nullptr && dl->type() == JsonType::Bool) {
        r.download = dl->as_bool();
    }
    return r;
}

std::string PrepareSyncRequest::encode() const {
    Json vv = Json::array_value();
    for (const auto& [device, counter] : version_vector) {
        Json entry = Json::object_value();
        entry.set("device", Json::string_value(device));
        entry.set("counter", Json::int_value(static_cast<std::int64_t>(counter)));
        vv.push(std::move(entry));
    }
    Json j = Json::object_value();
    j.set("missingHashes", Json::parse(encode_string_array(missing_hashes)).value_or(Json::array_value()));
    j.set("pin", Json::string_value(pin));
    j.set("prefsPayload", Json::string_value(prefs_payload));
    j.set("senderFingerprint", Json::string_value(sender_fingerprint));
    j.set("versionVector", std::move(vv));
    return j.encode();
}

std::optional<PrepareSyncRequest> PrepareSyncRequest::decode(std::string_view text) {
    auto root = Json::parse(text);
    if (!root || root->type() != JsonType::Object) return std::nullopt;
    PrepareSyncRequest r;
    auto hashes = decode_string_array(root->find("missingHashes"));
    if (!hashes) return std::nullopt;
    r.missing_hashes = std::move(*hashes);
    if (const auto* fp = root->find("senderFingerprint"); fp != nullptr && fp->type() == JsonType::Str) {
        r.sender_fingerprint = fp->as_string();
    }
    if (const auto* pin = root->find("pin"); pin != nullptr && pin->type() == JsonType::Str) {
        r.pin = pin->as_string();
    }
    if (const auto* prefs = root->find("prefsPayload"); prefs != nullptr && prefs->type() == JsonType::Str) {
        r.prefs_payload = prefs->as_string();
    }
    const auto* vv = root->find("versionVector");
    if (vv != nullptr && vv->type() == JsonType::Array) {
        for (const auto& entry : vv->as_array()) {
            const auto* device = entry.find("device");
            const auto* counter = entry.find("counter");
            if (device != nullptr && counter != nullptr && device->type() == JsonType::Str &&
                counter->type() == JsonType::Int && counter->as_int() >= 0) {
                r.version_vector.emplace_back(device->as_string(),
                                              static_cast<std::uint64_t>(counter->as_int()));
            }
        }
    }
    return r;
}

std::string PrepareSyncResponse::encode() const {
    Json j = Json::object_value();
    j.set("grantedHashes", Json::parse(encode_string_array(granted_hashes)).value_or(Json::array_value()));
    j.set("sessionId", Json::string_value(session_id));
    j.set("tokens", Json::parse(encode_string_array(tokens)).value_or(Json::array_value()));
    return j.encode();
}

std::optional<PrepareSyncResponse> PrepareSyncResponse::decode(std::string_view text) {
    auto root = Json::parse(text);
    if (!root || root->type() != JsonType::Object) return std::nullopt;
    const auto* sid = root->find("sessionId");
    if (sid == nullptr || sid->type() != JsonType::Str) return std::nullopt;
    auto hashes = decode_string_array(root->find("grantedHashes"));
    auto tokens = decode_string_array(root->find("tokens"));
    if (!hashes || !tokens || hashes->size() != tokens->size()) return std::nullopt;
    PrepareSyncResponse r;
    r.session_id = sid->as_string();
    r.granted_hashes = std::move(*hashes);
    r.tokens = std::move(*tokens);
    return r;
}

std::string protocol_test_vector() {
    DeviceInfo d;
    d.alias = "Aster Device";
    d.fingerprint = "00112233445566778899aabbccddeeff";
    PrepareSyncRequest req;
    req.sender_fingerprint = d.fingerprint;
    req.missing_hashes = {"aabbccdd", "11223344"};
    req.version_vector = {{"device-A", 3}, {"device-B", 1}};
    PrepareSyncResponse resp;
    resp.session_id = "session-0001";
    resp.granted_hashes = req.missing_hashes;
    resp.tokens = {"token-a", "token-b"};

    InfoResponse info;
    info.alias = d.alias;
    info.fingerprint = d.fingerprint;
    Json routes = Json::array_value();
    for (const auto r : {kRouteInfo, kRouteRegister, kRoutePrepareSync, kRouteChunk,
                         kRouteCancel, kRoutePrefsSync}) {
        routes.push(Json::string_value(std::string{r}));
    }
    Json trust = Json::object_value();
    trust.set("inviteTtlMs", Json::int_value(static_cast<std::int64_t>(kInviteTtlMs)));
    trust.set("nonceCacheSize", Json::int_value(static_cast<std::int64_t>(kNonceCacheSize)));
    trust.set("pinMaxAttempts", Json::int_value(static_cast<std::int64_t>(kPinMaxAttempts)));
    Json session = Json::object_value();
    session.set("chunkToken", Json::string_value(chunk_token(resp.session_id, "aabbccdd")));
    session.set("sessionId", Json::string_value(resp.session_id));

    Json root = Json::object_value();
    root.set("apiPrefix", Json::string_value(std::string{kApiPrefix}));
    root.set("chunkSize", Json::int_value(static_cast<std::int64_t>(kChunkSize)));
    root.set("device", Json::parse(d.encode()).value_or(Json::null_value()));
    root.set("httpRequest", Json::string_value(
        "POST /api/aster/v1/register HTTP/1.1\r\nContent-Length: 2\r\n\r\n{}"));
    root.set("info", Json::parse(info.encode()).value_or(Json::null_value()));
    root.set("multicastGroup", Json::string_value(std::string{kMulticastGroup}));
    root.set("port", Json::int_value(static_cast<std::int64_t>(kDefaultPort)));
    root.set("prepareRequest", Json::parse(req.encode()).value_or(Json::null_value()));
    root.set("prepareResponse", Json::parse(resp.encode()).value_or(Json::null_value()));
    root.set("protocolVersion", Json::string_value(std::string{kProtocolVersion}));
    root.set("routes", std::move(routes));
    root.set("session", std::move(session));
    root.set("trustPolicy", std::move(trust));
    const std::string encoded = root.encode();
    return encoded + "\n" + base::sha256(encoded).hex();
}

} // namespace aster::sync
