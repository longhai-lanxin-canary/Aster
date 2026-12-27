#include "test_framework.hpp"

#include <aster/base/sha256.hpp>
#include <aster/format/opc_package.hpp>
#include <aster/sync/bundle.hpp>
#include <aster/sync/library_sync.hpp>

#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <string_view>
#include <vector>

using namespace aster;

namespace {

namespace fs = std::filesystem;

struct TempDir {
    fs::path path;
    explicit TempDir(std::string_view tag) {
        path = fs::temp_directory_path() / ("aster-lib-" + std::string{tag});
        std::error_code ec;
        fs::remove_all(path, ec);
        fs::create_directories(path, ec);
    }
    ~TempDir() {
        std::error_code ec;
        fs::remove_all(path, ec);
    }
};

format::OpcPart part(std::string name, std::string_view text) {
    format::OpcPart p;
    p.name = std::move(name);
    p.bytes.assign(reinterpret_cast<const base::Byte*>(text.data()),
                   reinterpret_cast<const base::Byte*>(text.data()) + text.size());
    p.mtime = 12345678;
    return p;
}

std::string document_xml(std::string_view text) {
    return "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>"
           "<w:document xmlns:w=\"http://schemas.openxmlformats.org/wordprocessingml/2006/main\">"
           "<w:body><w:p><w:r><w:t>" +
           std::string{text} + "</w:t></w:r></w:p></w:body></w:document>";
}

format::OpcPackage package_with_document(std::string_view doc_xml) {
    format::OpcPackage pkg;
    (void)pkg.add_part(part("[Content_Types].xml", "<Types/>"));
    (void)pkg.add_part(part("_rels/.rels", "<Relationships/>"));
    (void)pkg.add_part(part("word/document.xml", doc_xml));
    return pkg;
}

format::OpcPackage sample_package(std::string_view text) {
    return package_with_document(document_xml(text));
}

base::Result<sync::BundleView> make_bundle(std::string_view text, sync::VersionVector vv,
                                           std::string_view device) {
    const auto bundle =
        sync::create_bundle(sample_package(text), std::move(vv), device);
    if (!bundle) return bundle.error();
    return sync::read_bundle(
        base::ByteView{bundle.value().data(), bundle.value().size()});
}

base::ByteBuffer packed_bytes(const format::OpcPackage& pkg) {
    auto bytes = format::default_opc_container().pack(pkg);
    return bytes ? std::move(bytes.value()) : base::ByteBuffer{};
}

std::string hash_of(const base::ByteBuffer& bytes) {
    return base::sha256(reinterpret_cast<const std::uint8_t*>(bytes.data()), bytes.size()).hex();
}

base::ByteBuffer read_file(const fs::path& path) {
    std::ifstream in{path, std::ios::binary};
    base::ByteBuffer out;
    if (!in) return out;
    std::string text{std::istreambuf_iterator<char>{in}, std::istreambuf_iterator<char>{}};
    out.assign(reinterpret_cast<const base::Byte*>(text.data()),
               reinterpret_cast<const base::Byte*>(text.data()) + text.size());
    return out;
}

void write_file(const fs::path& path, const base::ByteBuffer& bytes) {
    std::ofstream out{path, std::ios::binary | std::ios::trunc};
    out.write(reinterpret_cast<const char*>(bytes.data()),
              static_cast<std::streamsize>(bytes.size()));
}

std::string hash_string(std::string_view text) {
    return base::sha256(reinterpret_cast<const std::uint8_t*>(text.data()), text.size()).hex();
}

constexpr std::int64_t kNow = 1700000000000;

void test_adopt_and_persist() {
    TempDir dir{"adopt"};
    sync::SyncLibrary library{dir.path.string()};
    ASTER_CHECK(library.load().has_value());

    auto view = make_bundle("first version", {{"devA", 1}}, "devA");
    ASTER_CHECK(view.has_value());
    if (!view) return;

    auto outcome = library.apply_bundle(view.value(), "report.docx", kNow);
    ASTER_CHECK(outcome.has_value());
    if (!outcome) return;
    ASTER_CHECK(outcome.value().action == sync::LibraryAction::AdoptRemote);
    ASTER_CHECK(outcome.value().file_name == "report.docx");
    ASTER_CHECK(fs::exists(dir.path / "report.docx"));
    ASTER_CHECK(library.entries().size() == 1);

    const auto bytes = read_file(dir.path / "report.docx");
    ASTER_CHECK(!bytes.empty());
    ASTER_CHECK(outcome.value().sha256 == hash_of(bytes));
    ASTER_CHECK(library.entries().at("report.docx").version.at("devA") == 1);

    // 状态重载后一致
    sync::SyncLibrary reloaded{dir.path.string()};
    ASTER_CHECK(reloaded.load().has_value());
    ASTER_CHECK(reloaded.entries().size() == 1);
    ASTER_CHECK(reloaded.find("report.docx") != nullptr);
    if (reloaded.find("report.docx") != nullptr) {
        ASTER_CHECK(reloaded.find("report.docx")->sha256 == outcome.value().sha256);
        ASTER_CHECK(!reloaded.find("report.docx")->deleted);
    }

    // 确定性 JSON：重复保存字节完全一致
    sync::SyncLibrary copy{dir.path.string()};
    ASTER_CHECK(copy.load().has_value());
    ASTER_CHECK(copy.save().has_value());
    const auto state1 = read_file(dir.path / ".aster-sync" / "state.json");
    ASTER_CHECK(copy.save().has_value());
    const auto state2 = read_file(dir.path / ".aster-sync" / "state.json");
    ASTER_CHECK(!state1.empty() && state1 == state2);
}

void test_same_content_fast_forward() {
    TempDir dir{"same"};
    sync::SyncLibrary library{dir.path.string()};
    ASTER_CHECK(library.load().has_value());

    auto first = make_bundle("stable content", {{"devA", 1}}, "devA");
    ASTER_CHECK(first.has_value());
    if (!first) return;
    ASTER_CHECK(library.apply_bundle(first.value(), "note.docx", kNow).has_value());
    const auto before = read_file(dir.path / "note.docx");

    // 同一内容、更高的远端版本：只合并版本向量，不重写文件
    auto second = make_bundle("stable content", {{"devA", 9}, {"devB", 2}}, "devB");
    ASTER_CHECK(second.has_value());
    if (!second) return;
    auto outcome = library.apply_bundle(second.value(), "note.docx", kNow + 1000);
    ASTER_CHECK(outcome.has_value());
    if (!outcome) return;
    ASTER_CHECK(outcome.value().action == sync::LibraryAction::NoChange);
    ASTER_CHECK(read_file(dir.path / "note.docx") == before);
    const auto* entry = library.find("note.docx");
    ASTER_CHECK(entry != nullptr);
    if (entry != nullptr) {
        ASTER_CHECK(entry->version.at("devA") == 9);
        ASTER_CHECK(entry->version.at("devB") == 2);
    }
}

void test_local_newer_is_kept() {
    TempDir dir{"keep"};
    sync::SyncLibrary library{dir.path.string()};
    ASTER_CHECK(library.load().has_value());

    auto base_bundle = make_bundle("base", {{"devA", 1}}, "devA");
    ASTER_CHECK(base_bundle.has_value());
    if (!base_bundle) return;
    ASTER_CHECK(library.apply_bundle(base_bundle.value(), "doc.docx", kNow).has_value());

    // 本地修改：devB 计数器前进
    const auto local_bytes = packed_bytes(sample_package("local edit"));
    write_file(dir.path / "doc.docx", local_bytes);
    auto recorded = library.record_local_change("doc.docx", hash_of(local_bytes), "devB", kNow + 10);
    ASTER_CHECK(recorded.has_value());
    if (!recorded) return;
    ASTER_CHECK(recorded.value().version.at("devA") == 1);
    ASTER_CHECK(recorded.value().version.at("devB") == 1);

    // 远端基于 devA=1 的另一份修改：本地版本支配（devB 前进）→ 保留本地
    auto remote = make_bundle("remote variant", {{"devA", 1}}, "devA");
    ASTER_CHECK(remote.has_value());
    if (!remote) return;
    auto outcome = library.apply_bundle(remote.value(), "doc.docx", kNow + 20);
    ASTER_CHECK(outcome.has_value());
    if (!outcome) return;
    ASTER_CHECK(outcome.value().action == sync::LibraryAction::KeepLocal);
    ASTER_CHECK(read_file(dir.path / "doc.docx") == local_bytes);
}

void test_concurrent_edits_make_conflict_copy() {
    TempDir dir{"conflict"};
    sync::SyncLibrary library{dir.path.string()};
    ASTER_CHECK(library.load().has_value());

    auto base_bundle = make_bundle("shared base", {{"devA", 1}}, "devA");
    ASTER_CHECK(base_bundle.has_value());
    if (!base_bundle) return;
    ASTER_CHECK(library.apply_bundle(base_bundle.value(), "plan.docx", kNow).has_value());

    const auto local_bytes = packed_bytes(sample_package("local change"));
    write_file(dir.path / "plan.docx", local_bytes);
    ASTER_CHECK(library.record_local_change("plan.docx", hash_of(local_bytes), "devB", kNow + 5).has_value());

    // 远端在另一个分支上继续修改（devA=2 且新增 devC=1）→ 并发
    auto remote = make_bundle("remote change", {{"devA", 2}, {"devC", 1}}, "devA");
    ASTER_CHECK(remote.has_value());
    if (!remote) return;
    auto outcome = library.apply_bundle(remote.value(), "plan.docx", kNow + 10);
    ASTER_CHECK(outcome.has_value());
    if (!outcome) return;
    ASTER_CHECK(outcome.value().action == sync::LibraryAction::ConflictCopy);
    ASTER_CHECK(outcome.value().conflict_name.find(".aster-conflict-") != std::string::npos);
    ASTER_CHECK(outcome.value().conflict_name.find("devA") != std::string::npos);
    ASTER_CHECK(read_file(dir.path / "plan.docx") == local_bytes);  // 本地文件不被覆盖
    ASTER_CHECK(fs::exists(dir.path / outcome.value().conflict_name));
    const auto conflict_bytes = read_file(dir.path / outcome.value().conflict_name);
    ASTER_CHECK(!conflict_bytes.empty());
    ASTER_CHECK(hash_of(conflict_bytes) == outcome.value().sha256);
    ASTER_CHECK(library.entries().size() == 2);
    ASTER_CHECK(library.find("plan.docx") != nullptr);
    ASTER_CHECK(library.find(outcome.value().conflict_name) != nullptr);

    // 同一秒内再次冲突：副本名追加序号，不覆盖已有副本
    auto again = library.apply_bundle(remote.value(), "plan.docx", kNow + 10);
    ASTER_CHECK(again.has_value());
    if (!again) return;
    ASTER_CHECK(again.value().action == sync::LibraryAction::ConflictCopy);
    ASTER_CHECK(again.value().conflict_name != outcome.value().conflict_name);
    ASTER_CHECK(fs::exists(dir.path / again.value().conflict_name));
    ASTER_CHECK(library.entries().size() == 3);

    // 重载后冲突副本记录仍在
    sync::SyncLibrary reloaded{dir.path.string()};
    ASTER_CHECK(reloaded.load().has_value());
    ASTER_CHECK(reloaded.entries().size() == 3);
}

void test_delete_vs_modify() {
    TempDir dir{"delete"};
    sync::SyncLibrary library{dir.path.string()};
    ASTER_CHECK(library.load().has_value());

    // 1) 本地删除后远端修改到达：修改胜出 → 恢复文件
    auto base_bundle = make_bundle("v1", {{"devA", 1}}, "devA");
    ASTER_CHECK(base_bundle.has_value());
    if (!base_bundle) return;
    ASTER_CHECK(library.apply_bundle(base_bundle.value(), "a.docx", kNow).has_value());
    ASTER_CHECK(library.record_local_delete("a.docx", "devB", kNow + 1).has_value());
    ASTER_CHECK(!fs::exists(dir.path / "a.docx"));
    ASTER_CHECK(library.find("a.docx") != nullptr && library.find("a.docx")->deleted);
    ASTER_CHECK(library.find("a.docx")->version.at("devB") == 1);

    auto modified = make_bundle("v2 after delete", {{"devA", 2}}, "devA");
    ASTER_CHECK(modified.has_value());
    if (!modified) return;
    auto restored = library.apply_bundle(modified.value(), "a.docx", kNow + 2);
    ASTER_CHECK(restored.has_value());
    if (!restored) return;
    ASTER_CHECK(restored.value().action == sync::LibraryAction::AdoptRemote);
    ASTER_CHECK(fs::exists(dir.path / "a.docx"));
    ASTER_CHECK(!library.find("a.docx")->deleted);
    ASTER_CHECK(library.find("a.docx")->version.at("devA") == 2);
    ASTER_CHECK(library.find("a.docx")->version.at("devB") == 1);  // 墓碑计数器保留，不回退

    // 2) 远端删除 vs 本地已修改（并发）→ 修改胜出，拒绝删除
    const auto local_bytes = packed_bytes(sample_package("local edit after remote knew"));
    write_file(dir.path / "a.docx", local_bytes);
    ASTER_CHECK(library.record_local_change("a.docx", hash_of(local_bytes), "devB", kNow + 3).has_value());
    auto rejected = library.accept_remote_delete("a.docx", {{"devA", 5}, {"devC", 1}}, kNow + 4);
    ASTER_CHECK(rejected.has_value());
    if (!rejected) return;
    ASTER_CHECK(!rejected.value());  // false = 修改胜出
    ASTER_CHECK(fs::exists(dir.path / "a.docx"));
    ASTER_CHECK(!library.find("a.docx")->deleted);

    // 3) 远端删除支配本地版本（远端已见过 devB=2）→ 落墓碑并删除文件
    ASTER_CHECK(library.find("a.docx")->version.at("devB") == 2);
    auto accepted = library.accept_remote_delete("a.docx", {{"devA", 5}, {"devB", 2}}, kNow + 5);
    ASTER_CHECK(accepted.has_value());
    if (!accepted) return;
    ASTER_CHECK(accepted.value());
    ASTER_CHECK(!fs::exists(dir.path / "a.docx"));
    ASTER_CHECK(library.find("a.docx")->deleted);
    ASTER_CHECK(library.find("a.docx")->deleted_at_ms == kNow + 5);

    // 4) 双方都已删除：远端删除被接受，版本合并推进（墓碑保留至过期）
    ASTER_CHECK(library.record_local_delete("a.docx", "devB", kNow + 6).has_value());
    ASTER_CHECK(library.find("a.docx")->version.at("devB") == 3);
    auto merged = library.accept_remote_delete("a.docx", {{"devA", 10}}, kNow + 7);
    ASTER_CHECK(merged.has_value());
    if (!merged) return;
    ASTER_CHECK(merged.value());
    ASTER_CHECK(library.find("a.docx")->deleted);
    ASTER_CHECK(library.find("a.docx")->version.at("devA") == 10);
    ASTER_CHECK(library.find("a.docx")->version.at("devB") == 3);
    ASTER_CHECK(!fs::exists(dir.path / "a.docx"));
}

void test_tombstone_expiry() {
    TempDir dir{"tombstone"};
    sync::SyncLibrary library{dir.path.string()};
    ASTER_CHECK(library.load().has_value());

    auto bundle = make_bundle("to be deleted", {{"devA", 1}}, "devA");
    ASTER_CHECK(bundle.has_value());
    if (!bundle) return;
    ASTER_CHECK(library.apply_bundle(bundle.value(), "old.docx", kNow).has_value());
    ASTER_CHECK(library.record_local_delete("old.docx", "devA", kNow).has_value());

    ASTER_CHECK(library.purge_tombstones(kNow + sync::kTombstoneRetentionMs - 1) == 0);
    ASTER_CHECK(library.find("old.docx") != nullptr);
    ASTER_CHECK(library.purge_tombstones(kNow + sync::kTombstoneRetentionMs) == 1);
    ASTER_CHECK(library.find("old.docx") == nullptr);

    sync::SyncLibrary reloaded{dir.path.string()};
    ASTER_CHECK(reloaded.load().has_value());
    ASTER_CHECK(reloaded.entries().empty());
}

void test_rejections() {
    TempDir dir{"reject"};
    sync::SyncLibrary library{dir.path.string()};
    ASTER_CHECK(library.load().has_value());

    auto good = make_bundle("good content", {{"devA", 1}}, "devA");
    ASTER_CHECK(good.has_value());
    if (!good) return;

    // 非法文件名：路径穿越 / 子目录 / 隐藏文件 / 非 docx
    for (const char* bad : {"../evil.docx", "sub/x.docx", ".hidden.docx", "note.txt", "..",
                            "a\\b.docx", ""}) {
        auto outcome = library.apply_bundle(good.value(), bad, kNow);
        ASTER_CHECK(!outcome.has_value());
    }
    ASTER_CHECK(library.entries().empty());
    ASTER_CHECK(!fs::exists(dir.path / "evil.docx"));

    // 保真门禁：document.xml 畸形 → 入库前被拒，不写文件、不改状态
    auto malformed = package_with_document("<w:document><w:body><w:p>");
    auto raw = sync::create_bundle(malformed, {{"devA", 1}}, "devA");
    ASTER_CHECK(raw.has_value());
    if (raw) {
        auto view = sync::read_bundle(base::ByteView{raw.value().data(), raw.value().size()});
        ASTER_CHECK(view.has_value());
        if (view) {
            auto outcome = library.apply_bundle(view.value(), "broken.docx", kNow);
            ASTER_CHECK(!outcome.has_value());
        }
    }
    ASTER_CHECK(library.entries().empty());
    ASTER_CHECK(!fs::exists(dir.path / "broken.docx"));

    // 损坏的 CAS 块（通过校验和才可读，篡改后 read_bundle 直接拒绝）
    auto tampered = good.value();
    ASTER_CHECK(!tampered.chunks.empty());
    if (!tampered.chunks.empty()) {
        tampered.chunks.begin()->second[0] ^= std::byte{0xff};
        auto outcome = library.apply_bundle(tampered, "tampered.docx", kNow);
        ASTER_CHECK(!outcome.has_value());
    }
    ASTER_CHECK(library.entries().empty());

    // 状态文件损坏 → CorruptData
    fs::create_directories(dir.path / ".aster-sync");
    {
        std::ofstream out{dir.path / ".aster-sync" / "state.json", std::ios::binary};
        out << "{not valid json";
    }
    sync::SyncLibrary broken{dir.path.string()};
    auto loaded = broken.load();
    ASTER_CHECK(!loaded.has_value());
    ASTER_CHECK(loaded.error().code == base::ErrorCode::CorruptData);

    // 本地记录也拒绝非法名称
    ASTER_CHECK(!library.record_local_change("../x.docx", hash_string("x"), "devA", kNow).has_value());
    ASTER_CHECK(!library.record_local_delete("../x.docx", "devA", kNow).has_value());
}

} // namespace

void register_sync_library_tests() {
    ASTER_CASE("sync library: adopt and persist state", test_adopt_and_persist);
    ASTER_CASE("sync library: same content fast-forwards versions", test_same_content_fast_forward);
    ASTER_CASE("sync library: local newer edit is kept", test_local_newer_is_kept);
    ASTER_CASE("sync library: concurrent edits make conflict copies", test_concurrent_edits_make_conflict_copy);
    ASTER_CASE("sync library: delete vs modify favours modification", test_delete_vs_modify);
    ASTER_CASE("sync library: tombstones expire after 90 days", test_tombstone_expiry);
    ASTER_CASE("sync library: reject invalid names, tampering and corrupt state", test_rejections);
}
