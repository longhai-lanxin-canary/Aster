#include <aster/sync/bundle.hpp>

#include <aster/base/sha256.hpp>
#include <aster/format/opc_package.hpp>
#include <aster/sync/json.hpp>
#include <aster/sync/protocol.hpp>

#include <algorithm>
#include <limits>
#include <optional>
#include <set>
#include <utility>

namespace aster::sync {
namespace {

using base::ByteBuffer;
using base::ByteView;
using base::Error;
using base::ErrorCode;
using base::Result;

std::string chunk_part_name(std::string_view hash) {
    return std::string{kBundleChunkPrefix} + std::string{hash};
}

std::string encode_manifest(const BundleManifest& m) {
    Json parts = Json::array_value();
    for (const auto& p : m.parts) {
        Json j = Json::object_value();
        j.set("bitFlag", Json::int_value(static_cast<std::int64_t>(p.bit_flag)));
        j.set("chunkHashes", Json::parse([&] {
            Json a = Json::array_value();
            for (const auto& h : p.chunk_hashes) a.push(Json::string_value(h));
            return a.encode();
        }()).value_or(Json::array_value()));
        j.set("comment", Json::string_value(p.comment));
        j.set("compressionMethod", Json::int_value(static_cast<std::int64_t>(p.compression_method)));
        j.set("externalAttr", Json::int_value(static_cast<std::int64_t>(p.external_attr)));
        j.set("internalAttr", Json::int_value(static_cast<std::int64_t>(p.internal_attr)));
        j.set("mtime", Json::int_value(p.mtime));
        j.set("name", Json::string_value(p.name));
        j.set("sha256", Json::string_value(p.sha256));
        j.set("size", Json::int_value(static_cast<std::int64_t>(p.size)));
        j.set("versionMadeBy", Json::int_value(static_cast<std::int64_t>(p.version_made_by)));
        j.set("versionNeeded", Json::int_value(static_cast<std::int64_t>(p.version_needed)));
        parts.push(std::move(j));
    }
    Json vv = Json::array_value();
    for (const auto& [device, counter] : m.version_vector) {
        Json e = Json::object_value();
        e.set("counter", Json::int_value(static_cast<std::int64_t>(counter)));
        e.set("device", Json::string_value(device));
        vv.push(std::move(e));
    }
    Json root = Json::object_value();
    root.set("deviceId", Json::string_value(m.device_id));
    root.set("parts", std::move(parts));
    root.set("protocolVersion", Json::string_value(m.protocol_version));
    root.set("versionVector", std::move(vv));
    return root.encode();
}

template <typename T>
std::optional<T> integer(const Json* node) {
    if (node == nullptr || node->type() != JsonType::Int || node->as_int() < 0) return std::nullopt;
    const auto v = static_cast<std::uint64_t>(node->as_int());
    if (v > static_cast<std::uint64_t>(std::numeric_limits<T>::max())) return std::nullopt;
    return static_cast<T>(v);
}

std::optional<std::string> str(const Json* node) {
    if (node == nullptr || node->type() != JsonType::Str) return std::nullopt;
    return node->as_string();
}

std::optional<BundleManifest> decode_manifest(std::string_view text) {
    auto root = Json::parse(text);
    if (!root || root->type() != JsonType::Object) return std::nullopt;
    BundleManifest m;
    auto version = str(root->find("protocolVersion"));
    if (!version || *version != kProtocolVersion) return std::nullopt;
    m.protocol_version = *version;
    m.device_id = str(root->find("deviceId")).value_or("");

    const auto* vv = root->find("versionVector");
    if (vv == nullptr || vv->type() != JsonType::Array) return std::nullopt;
    for (const auto& e : vv->as_array()) {
        auto device = str(e.find("device"));
        auto counter = integer<std::uint64_t>(e.find("counter"));
        if (!device || !counter) return std::nullopt;
        m.version_vector.emplace_back(*device, *counter);
    }

    const auto* parts = root->find("parts");
    if (parts == nullptr || parts->type() != JsonType::Array) return std::nullopt;
    for (const auto& pj : parts->as_array()) {
        BundlePart p;
        auto name = str(pj.find("name"));
        auto sha = str(pj.find("sha256"));
        if (!name || !sha) return std::nullopt;
        p.name = *name;
        p.sha256 = *sha;
        p.size = integer<std::size_t>(pj.find("size")).value_or(0);
        p.compression_method = integer<std::uint16_t>(pj.find("compressionMethod")).value_or(8);
        p.version_made_by = integer<std::uint16_t>(pj.find("versionMadeBy")).value_or(20);
        p.version_needed = integer<std::uint16_t>(pj.find("versionNeeded")).value_or(20);
        p.bit_flag = integer<std::uint16_t>(pj.find("bitFlag")).value_or(0);
        p.internal_attr = integer<std::uint16_t>(pj.find("internalAttr")).value_or(0);
        p.external_attr = integer<std::uint32_t>(pj.find("externalAttr")).value_or(0);
        p.comment = str(pj.find("comment")).value_or("");
        if (const auto* mt = pj.find("mtime"); mt != nullptr && mt->type() == JsonType::Int) {
            p.mtime = mt->as_int();
        }
        const auto* hashes = pj.find("chunkHashes");
        if (hashes == nullptr || hashes->type() != JsonType::Array) return std::nullopt;
        for (const auto& h : hashes->as_array()) {
            if (h.type() != JsonType::Str) return std::nullopt;
            p.chunk_hashes.push_back(h.as_string());
        }
        m.parts.push_back(std::move(p));
    }
    return m;
}

format::OpcPart to_opc_part(const BundlePart& p, ByteBuffer bytes) {
    format::OpcPart part;
    part.name = p.name;
    part.bytes = std::move(bytes);
    part.compression_method = p.compression_method;
    part.version_made_by = p.version_made_by;
    part.version_needed = p.version_needed;
    part.bit_flag = p.bit_flag;
    part.internal_attr = p.internal_attr;
    part.external_attr = p.external_attr;
    part.mtime = p.mtime;
    part.comment = p.comment;
    return part;
}

Result<format::OpcPackage> build_bundle_package(const BundleManifest& manifest,
                                                 const std::map<std::string, ByteBuffer, std::less<>>& chunks,
                                                 const std::vector<std::string>& selected) {
    format::OpcPackage package;
    const std::string text = encode_manifest(manifest);
    format::OpcPart mf;
    mf.name = std::string{kBundleManifestName};
    mf.bytes.assign(reinterpret_cast<const std::byte*>(text.data()),
                      reinterpret_cast<const std::byte*>(text.data()) + text.size());
    auto added = package.add_part(std::move(mf));
    if (!added) return added.error();
    const std::set<std::string> wanted(selected.begin(), selected.end());
    for (const auto& [hash, bytes] : chunks) {
        if (!wanted.empty() && wanted.count(hash) == 0) continue;
        format::OpcPart cp;
        cp.name = chunk_part_name(hash);
        cp.bytes = bytes;
        added = package.add_part(std::move(cp));
        if (!added) return added.error();
    }
    return package;
}

} // namespace

Result<ByteBuffer> create_bundle(const format::OpcPackage& document, VersionVector version,
                                 std::string_view device_id) {
    const PackageIndex index = build_package_index(document);
    BundleManifest manifest;
    manifest.device_id = std::string{device_id};
    for (const auto& [device, counter] : version) {
        manifest.version_vector.emplace_back(device, counter);
    }
    std::map<std::string, ByteBuffer, std::less<>> chunks;
    for (const auto& part : index.parts) {
        const auto* src = document.part(part.name);
        if (src == nullptr) return Error::make(ErrorCode::CorruptData, "missing source part");
        BundlePart bp;
        bp.name = part.name;
        bp.size = part.size;
        bp.sha256 = part.sha256;
        bp.compression_method = part.compression_method;
        bp.version_made_by = part.version_made_by;
        bp.version_needed = part.version_needed;
        bp.bit_flag = part.bit_flag;
        bp.internal_attr = part.internal_attr;
        bp.external_attr = part.external_attr;
        bp.mtime = part.mtime;
        bp.comment = part.comment;
        for (const auto& chunk : part.chunks) {
            bp.chunk_hashes.push_back(chunk.hash);
            if (chunks.contains(chunk.hash)) continue;
            ByteBuffer data(src->bytes.begin() + static_cast<std::ptrdiff_t>(chunk.offset),
                            src->bytes.begin() + static_cast<std::ptrdiff_t>(chunk.offset + chunk.size));
            chunks.emplace(chunk.hash, std::move(data));
        }
        manifest.parts.push_back(std::move(bp));
    }
    auto package = build_bundle_package(manifest, chunks, {});
    if (!package) return package.error();
    return format::default_opc_container().pack(package.value());
}

Result<BundleView> read_bundle(ByteView bytes) {
    auto package = format::default_opc_container().unpack(bytes);
    if (!package) return package.error();
    const auto* mf = package.value().part(kBundleManifestName);
    if (mf == nullptr) return Error::make(ErrorCode::CorruptData, "missing bundle manifest");
    const std::string text(reinterpret_cast<const char*>(mf->bytes.data()), mf->bytes.size());
    auto manifest = decode_manifest(text);
    if (!manifest) return Error::make(ErrorCode::UnsupportedFormat, "invalid bundle manifest");

    BundleView view;
    view.manifest = std::move(*manifest);
    for (const auto& part : view.manifest.parts) {
        std::size_t expected_size = 0;
        for (const auto& hash : part.chunk_hashes) {
            const auto* cp = package.value().part(chunk_part_name(hash));
            if (cp == nullptr) {
                return Error::make(ErrorCode::CorruptData, "missing CAS chunk: " + hash);
            }
            const auto digest = base::sha256(
                reinterpret_cast<const std::uint8_t*>(cp->bytes.data()), cp->bytes.size()).hex();
            if (digest != hash) {
                return Error::make(ErrorCode::CorruptData, "CAS chunk checksum mismatch: " + hash);
            }
            expected_size += cp->bytes.size();
            view.chunks.insert_or_assign(hash, cp->bytes);
            view.total_bytes += cp->bytes.size();
        }
        if (expected_size != part.size) {
            return Error::make(ErrorCode::CorruptData, "part size mismatch: " + part.name);
        }
    }
    return view;
}

std::vector<std::string> missing_bundle_chunks(const BundleView& bundle,
                                               const std::vector<std::string>& available) {
    const std::set<std::string> have(available.begin(), available.end());
    std::vector<std::string> out;
    std::set<std::string> emitted;
    for (const auto& part : bundle.manifest.parts) {
        for (const auto& hash : part.chunk_hashes) {
            if (have.count(hash) == 0 && emitted.insert(hash).second) out.push_back(hash);
        }
    }
    return out;
}

Result<format::OpcPackage> apply_bundle(const BundleView& bundle) {
    format::OpcPackage out;
    for (const auto& p : bundle.manifest.parts) {
        ByteBuffer bytes;
        bytes.reserve(p.size);
        for (const auto& hash : p.chunk_hashes) {
            const auto it = bundle.chunks.find(hash);
            if (it == bundle.chunks.end()) {
                return Error::make(ErrorCode::CorruptData, "chunk not loaded: " + hash);
            }
            bytes.insert(bytes.end(), it->second.begin(), it->second.end());
        }
        if (bytes.size() != p.size) {
            return Error::make(ErrorCode::CorruptData, "reassembled size mismatch: " + p.name);
        }
        const auto digest = base::sha256(
            reinterpret_cast<const std::uint8_t*>(bytes.data()), bytes.size()).hex();
        if (digest != p.sha256) {
            return Error::make(ErrorCode::CorruptData, "reassembled part checksum mismatch: " + p.name);
        }
        auto added = out.add_part(to_opc_part(p, std::move(bytes)));
        if (!added) return added.error();
    }
    return out;
}

Result<ByteBuffer> repack_bundle(const BundleView& bundle) {
    auto package = build_bundle_package(bundle.manifest, bundle.chunks, {});
    if (!package) return package.error();
    return format::default_opc_container().pack(package.value());
}

} // namespace aster::sync
