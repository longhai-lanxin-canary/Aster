#include "test_framework.hpp"

#include <aster/sync/prefs_db.hpp>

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
        path = fs::temp_directory_path() / ("aster-prefs-" + std::string{tag});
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

sync::Hlc hlc(std::uint64_t wall, std::string node) {
    return sync::Hlc{wall, 0, std::move(node)};
}

std::string value_of(const sync::PrefsDatabase& db, std::string_view key) {
    const auto e = db.store().get(key);
    return e ? e->value : std::string{"<none>"};
}

bool tombstoned(const sync::PrefsDatabase& db, std::string_view key) {
    const auto e = db.store().get(key);
    return e && e->tombstone;
}

sync::PrefEntry user_entry(std::string key, std::string value, std::uint64_t wall,
                           std::string node, bool tombstone = false) {
    sync::PrefEntry e;
    e.key = std::move(key);
    e.value = std::move(value);
    e.clock = hlc(wall, std::move(node));
    e.tombstone = tombstone;
    e.scope = sync::PrefScope::User;
    return e;
}

void test_persist_and_scope() {
    TempDir dir{"persist"};
    const std::string path = (dir.path / "prefs.db").string();

    sync::PrefsDatabase db{path, "devA"};
    ASTER_CHECK(db.load().has_value());
    auto set1 = db.set("ui.theme", "dark", hlc(1000, "devA"), sync::PrefScope::User);
    ASTER_CHECK(set1.has_value() && set1.value());
    auto set2 = db.set("path.home", "/home/secret", hlc(1001, "devA"), sync::PrefScope::Device);
    ASTER_CHECK(set2.has_value() && set2.value());
    ASTER_CHECK(fs::exists(path));
    ASTER_CHECK(db.snapshot_count() == 2);

    sync::PrefsDatabase reloaded{path, "devA"};
    ASTER_CHECK(reloaded.load().has_value());
    ASTER_CHECK(value_of(reloaded, "ui.theme") == "dark");
    ASTER_CHECK(value_of(reloaded, "path.home") == "/home/secret");
    ASTER_CHECK(reloaded.snapshot_count() == 2);

    // device 作用域永不进入导出包
    const std::string exported = reloaded.export_user_bundle();
    ASTER_CHECK(exported.find("ui.theme") != std::string::npos);
    ASTER_CHECK(exported.find("path.home") == std::string::npos);
    ASTER_CHECK(exported.find("/home/secret") == std::string::npos);

    // 确定性落盘 + 导出稳定
    const std::string first = read_text(path);
    ASTER_CHECK(reloaded.save().has_value());
    ASTER_CHECK(read_text(path) == first);
    ASTER_CHECK(reloaded.export_user_bundle() == exported);
    ASTER_CHECK(exported.find("\"schema\":1") != std::string::npos);
}

void test_convergent_merge_and_tombstones() {
    TempDir dir{"merge"};
    sync::PrefsDatabase a{(dir.path / "a.db").string(), "devA"};
    sync::PrefsDatabase b{(dir.path / "b.db").string(), "devB"};
    ASTER_CHECK(a.load().has_value());
    ASTER_CHECK(b.load().has_value());

    ASTER_CHECK(a.set("ui.theme", "dark", hlc(100, "devA"), sync::PrefScope::User).value());
    ASTER_CHECK(a.set("editor.font", "14", hlc(101, "devA"), sync::PrefScope::User).value());
    const std::string a_early = a.export_user_bundle();

    ASTER_CHECK(b.set("ui.theme", "light", hlc(102, "devB"), sync::PrefScope::User).value());
    ASTER_CHECK(b.set("path.home", "/mnt/private", hlc(103, "devB"), sync::PrefScope::Device).value());

    // A 导入 B：theme 被更新的 B 覆盖，font 保留
    auto applied = a.import_user_bundle(b.export_user_bundle(), 1000);
    ASTER_CHECK(applied.has_value());
    if (applied) ASTER_CHECK(applied.value() == 1);
    ASTER_CHECK(value_of(a, "ui.theme") == "light");
    ASTER_CHECK(value_of(a, "editor.font") == "14");
    ASTER_CHECK(value_of(a, "path.home") == "<none>");  // device 条目不随包传播

    // B 导入 A 的旧包：theme 保持 light（B 的 102 更新），font 被补上
    auto applied_b = b.import_user_bundle(a_early, 2000);
    ASTER_CHECK(applied_b.has_value());
    if (applied_b) ASTER_CHECK(applied_b.value() == 1);
    ASTER_CHECK(value_of(b, "ui.theme") == "light");
    ASTER_CHECK(value_of(b, "editor.font") == "14");

    // 墓碑传播：A 删除 editor.font，B 合并后同样删除
    ASTER_CHECK(a.remove("editor.font", hlc(110, "devA")).value());
    ASTER_CHECK(tombstoned(a, "editor.font"));
    auto applied_del = b.import_user_bundle(a.export_user_bundle(), 3000);
    ASTER_CHECK(applied_del.has_value());
    if (applied_del) ASTER_CHECK(applied_del.value() == 1);
    ASTER_CHECK(tombstoned(b, "editor.font"));
    ASTER_CHECK(value_of(b, "editor.font").empty());

    // 收敛后的用户视图导出完全一致（确定性互操作）
    ASTER_CHECK(a.export_user_bundle() == b.export_user_bundle());
}

void test_rollback_within_window() {
    TempDir dir{"rollback"};
    const std::string path = (dir.path / "prefs.db").string();
    sync::PrefsDatabase db{path, "devA"};
    ASTER_CHECK(db.load().has_value());

    constexpr std::int64_t t0 = 1700000000000;
    ASTER_CHECK(db.set("ui.theme", "light", hlc(static_cast<std::uint64_t>(t0), "devA"),
                       sync::PrefScope::User).value());
    ASTER_CHECK(db.set("ui.theme", "dark", hlc(static_cast<std::uint64_t>(t0 + 1000), "devA"),
                       sync::PrefScope::User).value());
    ASTER_CHECK(db.set("ui.font", "14", hlc(static_cast<std::uint64_t>(t0 + 2000), "devA"),
                       sync::PrefScope::User).value());
    ASTER_CHECK(db.set("path.home", "/home/secret",
                       hlc(static_cast<std::uint64_t>(t0 + 2500), "devA"),
                       sync::PrefScope::Device).value());

    // 回滚到 t0+1000 之前：theme 恢复为 light，之后新增的 ui.font 被墓碑删除，device 条目不动
    const std::int64_t rollback_at = t0 + 5000;
    auto restored = db.rollback(t0 + 1000, rollback_at);
    ASTER_CHECK(restored.has_value());
    if (restored) ASTER_CHECK(restored.value() == 1);
    ASTER_CHECK(value_of(db, "ui.theme") == "light");
    ASTER_CHECK(tombstoned(db, "ui.font"));
    ASTER_CHECK(value_of(db, "path.home") == "/home/secret");

    // 回滚结果带新时钟，能在后续合并中胜出
    const auto theme = db.store().get("ui.theme");
    ASTER_CHECK(theme.has_value());
    if (theme) {
        ASTER_CHECK(theme->clock.wall_ms == static_cast<std::uint64_t>(rollback_at));
        ASTER_CHECK(theme->clock.node_id == "devA");
    }
    sync::PrefsDatabase peer{(dir.path / "peer.db").string(), "devB"};
    ASTER_CHECK(peer.load().has_value());
    ASTER_CHECK(peer.set("ui.theme", "dark", hlc(static_cast<std::uint64_t>(t0 + 3000), "devB"),
                         sync::PrefScope::User).value());
    auto merged = peer.import_user_bundle(db.export_user_bundle(), t0 + 6000);
    ASTER_CHECK(merged.has_value());
    if (merged) ASTER_CHECK(merged.value() == 2);  // theme 更新 + 墓碑传播
    ASTER_CHECK(value_of(peer, "ui.theme") == "light");
    ASTER_CHECK(tombstoned(peer, "ui.font"));

    // 没有更早的快照 → NotFound
    auto missing = db.rollback(t0 - 1, rollback_at);
    ASTER_CHECK(!missing.has_value());
    if (!missing) ASTER_CHECK(missing.error().code == base::ErrorCode::NotFound);

    // 回滚已落盘
    sync::PrefsDatabase reloaded{path, "devA"};
    ASTER_CHECK(reloaded.load().has_value());
    ASTER_CHECK(value_of(reloaded, "ui.theme") == "light");
    ASTER_CHECK(tombstoned(reloaded, "ui.font"));
}

void test_snapshot_expiry() {
    TempDir dir{"expiry"};
    sync::PrefsDatabase db{(dir.path / "prefs.db").string(), "devA"};
    ASTER_CHECK(db.load().has_value());

    constexpr std::int64_t t0 = 1700000000000;
    constexpr std::int64_t day = 24LL * 3600 * 1000;
    for (std::uint64_t i = 0; i < 3; ++i) {
        ASTER_CHECK(db.set("ui.theme", "v" + std::to_string(i),
                           hlc(static_cast<std::uint64_t>(t0 + static_cast<std::int64_t>(i) * 10 * day),
                               "devA"),
                           sync::PrefScope::User).value());
    }
    ASTER_CHECK(db.snapshot_count() == 3);

    // 第 4 次修改发生在 40 天后：40 天前的快照被清理，10 天前的恰好保留
    ASTER_CHECK(db.set("ui.theme", "v3", hlc(static_cast<std::uint64_t>(t0 + 40 * day), "devA"),
                       sync::PrefScope::User).value());
    ASTER_CHECK(db.snapshot_count() == 3);
    auto expired = db.rollback(t0 + 5 * day, t0 + 40 * day);
    ASTER_CHECK(!expired.has_value());
    if (!expired) ASTER_CHECK(expired.error().code == base::ErrorCode::NotFound);

    auto kept = db.rollback(t0 + 15 * day, t0 + 40 * day);
    ASTER_CHECK(kept.has_value());
    ASTER_CHECK(value_of(db, "ui.theme") == "v0");
}

void test_rejections_and_validation() {
    TempDir dir{"reject"};
    const std::string path = (dir.path / "prefs.db").string();
    sync::PrefsDatabase db{path, "devA"};
    ASTER_CHECK(db.load().has_value());
    ASTER_CHECK(db.set("ui.theme", "dark", hlc(100, "devA"), sync::PrefScope::User).value());
    const std::string before = read_text(path);
    const std::size_t snapshots_before = db.snapshot_count();

    const char* bad_bundles[] = {
        "not json",
        "[]",
        "{\"schema\":2,\"entries\":[]}",
        "{\"schema\":1}",
        "{\"schema\":1,\"entries\":[{\"key\":\"x\",\"value\":\"y\",\"tombstone\":false}]}",
        "{\"schema\":1,\"entries\":[{\"key\":\"\",\"value\":\"y\",\"tombstone\":false,"
        "\"clock\":{\"wallMs\":1,\"counter\":0,\"node\":\"A\"}}]}",
        "{\"schema\":1,\"entries\":[{\"key\":\"x\",\"value\":\"y\",\"tombstone\":false,"
        "\"clock\":{\"wallMs\":-1,\"counter\":0,\"node\":\"A\"}}]}",
        "{\"schema\":1,\"entries\":[{\"key\":\"x\",\"value\":\"y\",\"tombstone\":false,"
        "\"clock\":{\"wallMs\":1,\"counter\":0,\"node\":\"A\"}},"
        "{\"key\":\"x\",\"value\":\"z\",\"tombstone\":false,"
        "\"clock\":{\"wallMs\":2,\"counter\":0,\"node\":\"A\"}}]}",
    };
    for (const char* text : bad_bundles) {
        auto imported = db.import_user_bundle(text, 500);
        ASTER_CHECK(!imported.has_value());
    }
    ASTER_CHECK(value_of(db, "ui.theme") == "dark");
    ASTER_CHECK(db.snapshot_count() == snapshots_before);
    ASTER_CHECK(read_text(path) == before);

    // merge_remote 拒绝 device 作用域与陈旧时钟
    sync::PrefEntry device_entry = user_entry("path.home", "/x", 999, "devB");
    device_entry.scope = sync::PrefScope::Device;
    auto rejected_device = db.merge_remote(device_entry, 1000);
    ASTER_CHECK(rejected_device.has_value() && !rejected_device.value());
    ASTER_CHECK(value_of(db, "path.home") == "<none>");

    auto stale = db.merge_remote(user_entry("ui.theme", "light", 50, "devB"), 1000);
    ASTER_CHECK(stale.has_value() && !stale.value());
    ASTER_CHECK(value_of(db, "ui.theme") == "dark");

    auto fresh = db.merge_remote(user_entry("ui.theme", "light", 200, "devB"), 1000);
    ASTER_CHECK(fresh.has_value() && fresh.value());
    ASTER_CHECK(value_of(db, "ui.theme") == "light");

    // 空 key / 空 node 的本地写入被拒
    ASTER_CHECK(!db.set("", "x", hlc(300, "devA"), sync::PrefScope::User).has_value());
    ASTER_CHECK(!db.set("k", "x", hlc(300, ""), sync::PrefScope::User).has_value());

    // 损坏的 prefs.db → CorruptData
    {
        std::ofstream out{path, std::ios::binary | std::ios::trunc};
        out << "{broken";
    }
    sync::PrefsDatabase broken{path, "devA"};
    auto loaded = broken.load();
    ASTER_CHECK(!loaded.has_value());
    if (!loaded) ASTER_CHECK(loaded.error().code == base::ErrorCode::CorruptData);
}

} // namespace

void register_sync_prefs_tests() {
    ASTER_CASE("prefs db: persist user/device scope and deterministic save", test_persist_and_scope);
    ASTER_CASE("prefs db: convergent LWW merge and tombstone propagation", test_convergent_merge_and_tombstones);
    ASTER_CASE("prefs db: 30-day rollback yields fresh clocks", test_rollback_within_window);
    ASTER_CASE("prefs db: snapshots expire after 30 days", test_snapshot_expiry);
    ASTER_CASE("prefs db: reject malformed bundles and stale/device entries", test_rejections_and_validation);
}
