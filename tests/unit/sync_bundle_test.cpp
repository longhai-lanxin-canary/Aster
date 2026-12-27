#include "test_framework.hpp"

#include <aster/base/sha256.hpp>
#include <aster/format/opc_package.hpp>
#include <aster/sync/bundle.hpp>
#include <aster/sync/cas_index.hpp>

#include <string>
#include <vector>

using namespace aster;

namespace {

format::OpcPart make_part(std::string name, base::ByteBuffer bytes) {
    format::OpcPart p;
    p.name = std::move(name);
    p.bytes = std::move(bytes);
    p.mtime = 12345678;
    p.comment = "meta";
    return p;
}

base::ByteBuffer text_bytes(std::string_view s) {
    return base::ByteBuffer(reinterpret_cast<const base::Byte*>(s.data()),
                            reinterpret_cast<const base::Byte*>(s.data()) + s.size());
}

format::OpcPackage sample_package(bool edited = false) {
    format::OpcPackage pkg;
    (void)pkg.add_part(make_part("[Content_Types].xml", text_bytes("<Types/>")));
    (void)pkg.add_part(make_part("word/document.xml",
        text_bytes(edited ? "<w:document>edited text</w:document>"
                          : "<w:document>original text</w:document>")));
    base::ByteBuffer big(sync::kChunkSize + 17, std::byte{0x5a});
    (void)pkg.add_part(make_part("word/media/image.bin", std::move(big)));
    return pkg;
}

base::Result<sync::BundleView> read(const base::ByteBuffer& bytes) {
    return sync::read_bundle(base::ByteView{bytes.data(), bytes.size()});
}

void test_bundle_roundtrip() {
    const auto pkg = sample_package();
    const auto bundle = sync::create_bundle(pkg, sync::VersionVector{{"device-A", 2}}, "device-A");
    ASTER_CHECK(bundle.has_value());
    if (!bundle) return;
    auto view = read(bundle.value());
    ASTER_CHECK(view.has_value());
    if (!view) return;
    ASTER_CHECK(view.value().manifest.protocol_version == sync::kProtocolVersion);
    ASTER_CHECK(view.value().manifest.device_id == "device-A");
    ASTER_CHECK(view.value().manifest.version_vector.size() == 1);
    ASTER_CHECK(view.value().manifest.version_vector[0].first == "device-A");
    ASTER_CHECK(view.value().manifest.version_vector[0].second == 2);
    ASTER_CHECK(view.value().manifest.parts.size() == 3);
    // 大部件切成 2 块，其余各 1 块
    ASTER_CHECK(view.value().chunks.size() == 4);
    ASTER_CHECK(view.value().total_bytes == pkg.total_bytes());
    ASTER_CHECK(view.value().manifest.parts[2].chunk_hashes.size() == 2);
    ASTER_CHECK(view.value().manifest.parts[2].compression_method == 8);
    ASTER_CHECK(view.value().manifest.parts[2].mtime == 12345678);

    auto rebuilt = sync::apply_bundle(view.value());
    ASTER_CHECK(rebuilt.has_value());
    if (!rebuilt) return;
    ASTER_CHECK(rebuilt.value().part_count() == pkg.part_count());
    for (const auto* part : pkg.ordered_parts()) {
        const auto* other = rebuilt.value().part(part->name);
        ASTER_CHECK(other != nullptr);
        if (other == nullptr) continue;
        ASTER_CHECK(other->bytes == part->bytes);
        ASTER_CHECK(other->compression_method == part->compression_method);
        ASTER_CHECK(other->mtime == part->mtime);
        ASTER_CHECK(other->comment == part->comment);
    }
    // 载荷可再分发，编解码稳定
    const auto again = sync::repack_bundle(view.value());
    ASTER_CHECK(again.has_value());
    if (!again) return;
    const auto again_view = read(again.value());
    ASTER_CHECK(again_view.has_value());
    if (again_view) ASTER_CHECK(again_view.value().chunks.size() == view.value().chunks.size());
}

void test_bundle_delta() {
    const auto base = sync::create_bundle(sample_package(), sync::VersionVector{}, "A");
    const auto edited = sync::create_bundle(sample_package(true), sync::VersionVector{}, "A");
    ASTER_CHECK(base.has_value() && edited.has_value());
    if (!base || !edited) return;
    auto base_view = read(base.value());
    auto edited_view = read(edited.value());
    ASTER_CHECK(base_view.has_value() && edited_view.has_value());
    if (!base_view || !edited_view) return;

    std::vector<std::string> available;
    for (const auto& [hash, bytes] : base_view.value().chunks) {
        (void)bytes;
        available.push_back(hash);
    }
    const auto missing = sync::missing_bundle_chunks(edited_view.value(), available);
    // 只有 document.xml 那个块变化，其余 3 块（含两块大图）全部复用
    ASTER_CHECK(missing.size() == 1);
    std::size_t delta = 0;
    for (const auto& h : missing) {
        const auto it = edited_view.value().chunks.find(h);
        ASTER_CHECK(it != edited_view.value().chunks.end());
        if (it != edited_view.value().chunks.end()) delta += it->second.size();
    }
    ASTER_CHECK(delta < edited_view.value().total_bytes / 4);
}

void test_bundle_rejects_corruption() {
    const auto pkg = sample_package();
    const auto bundle = sync::create_bundle(pkg, sync::VersionVector{}, "A");
    ASTER_CHECK(bundle.has_value());
    if (!bundle) return;

    // 缺 manifest
    auto unpacked = format::default_opc_container().unpack(
        base::ByteView{bundle.value().data(), bundle.value().size()});
    ASTER_CHECK(unpacked.has_value());
    if (!unpacked) return;
    format::OpcPackage no_manifest;
    for (const auto* p : unpacked.value().ordered_parts()) {
        if (p->name == sync::kBundleManifestName) continue;
        (void)no_manifest.add_part(*p);
    }
    const auto broken = format::default_opc_container().pack(no_manifest);
    ASTER_CHECK(broken.has_value());
    if (broken) ASTER_CHECK(!read(broken.value()).has_value());

    // 篡改一个 CAS 块 → 校验和失败
    auto tampered = format::default_opc_container().unpack(
        base::ByteView{bundle.value().data(), bundle.value().size()});
    ASTER_CHECK(tampered.has_value());
    if (!tampered) return;
    std::string target;
    for (const auto* p : tampered.value().ordered_parts()) {
        if (p->name.rfind(sync::kBundleChunkPrefix, 0) == 0 &&
            p->name.find("chunks/") == 0 && !p->bytes.empty() && target.empty()) {
            target = p->name;
        }
    }
    ASTER_CHECK(!target.empty());
    auto* victim = tampered.value().part(target);
    ASTER_CHECK(victim != nullptr);
    if (victim != nullptr) victim->bytes[0] ^= std::byte{0xff};
    const auto tampered_zip = format::default_opc_container().pack(tampered.value());
    ASTER_CHECK(tampered_zip.has_value());
    if (tampered_zip) ASTER_CHECK(!read(tampered_zip.value()).has_value());

    // 随机字节不是合法载荷
    base::ByteBuffer junk(64, std::byte{0x01});
    ASTER_CHECK(!read(junk).has_value());
}

} // namespace

void register_sync_bundle_tests() {
    ASTER_CASE("sync bundle: CAS payload round-trip and metadata", test_bundle_roundtrip);
    ASTER_CASE("sync bundle: chunk-level delta", test_bundle_delta);
    ASTER_CASE("sync bundle: reject corruption and bad checksums", test_bundle_rejects_corruption);
}
