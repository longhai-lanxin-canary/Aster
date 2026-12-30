#include "test_framework.hpp"

#include <aster/sync/http_message.hpp>
#include <aster/sync/prefs_db.hpp>
#include <aster/sync/prefs_sync.hpp>
#include <aster/sync/protocol.hpp>

#include <filesystem>
#include <string>
#include <string_view>

using namespace aster;

namespace {

namespace fs = std::filesystem;

struct TempDir {
    fs::path path;
    explicit TempDir(std::string_view tag) {
        path = fs::temp_directory_path() / ("aster-prefs-sync-" + std::string{tag});
        std::error_code ec;
        fs::remove_all(path, ec);
        fs::create_directories(path, ec);
    }
    ~TempDir() {
        std::error_code ec;
        fs::remove_all(path, ec);
    }
};

sync::Hlc hlc(std::uint64_t wall, std::string node) {
    return sync::Hlc{wall, 0, std::move(node)};
}

sync::HttpRequest post_prefs(std::string body) {
    sync::HttpRequest req;
    req.method = sync::HttpMethod::Post;
    req.path = std::string{sync::kRoutePrefsSync};
    req.body = std::move(body);
    return req;
}

std::string value_of(const sync::PrefsDatabase& db, std::string_view key) {
    const auto e = db.store().get(key);
    return e ? e->value : std::string{"<none>"};
}

bool tombstoned(const sync::PrefsDatabase& db, std::string_view key) {
    const auto e = db.store().get(key);
    return e && e->tombstone;
}

void test_route_and_bidirectional_convergence() {
    ASTER_CHECK(match_route(post_prefs("{}")) == sync::ApiRoute::PrefsSync);
    ASTER_CHECK(route_path(sync::ApiRoute::PrefsSync) == sync::kRoutePrefsSync);
    ASTER_CHECK(sync::protocol_test_vector().find(std::string{sync::kRoutePrefsSync}) !=
                std::string::npos);

    TempDir dir{"converge"};
    sync::PrefsDatabase a{(dir.path / "a.db").string(), "devA"};
    sync::PrefsDatabase b{(dir.path / "b.db").string(), "devB"};
    ASTER_CHECK(a.load().has_value() && b.load().has_value());

    ASTER_CHECK(a.set("ui.theme", "light", hlc(1000, "devA"), sync::PrefScope::User).value());
    ASTER_CHECK(a.set("editor.font", "14", hlc(1010, "devA"), sync::PrefScope::User).value());
    ASTER_CHECK(a.set("path.home", "/home/devA", hlc(1020, "devA"),
                      sync::PrefScope::Device).value());
    ASTER_CHECK(b.set("ui.theme", "dark", hlc(1030, "devB"), sync::PrefScope::User).value());
    ASTER_CHECK(b.set("recent.doc", "report.docx", hlc(1040, "devB"),
                      sync::PrefScope::User).value());
    ASTER_CHECK(b.set("printer.default", "HP-LaserJet", hlc(1050, "devB"),
                      sync::PrefScope::Device).value());

    // 一次往返即双向收敛：A 发送 → B 合并并返回 → A 合并。
    sync::PrefsSyncExchange server(&b);
    sync::PrefsSyncExchange client(&a);
    const auto response = server.handle(post_prefs(a.export_user_bundle()), 2000);
    ASTER_CHECK(response.status == 200);
    ASTER_CHECK(server.requests() == 1 && server.applied() == 1 && server.rejected() == 0);
    const auto applied_a = client.apply_response(response, 2000);
    ASTER_CHECK(applied_a.has_value() && applied_a.value() == 2);

    ASTER_CHECK(value_of(a, "ui.theme") == "dark");
    ASTER_CHECK(value_of(b, "ui.theme") == "dark");
    ASTER_CHECK(value_of(a, "editor.font") == "14");
    ASTER_CHECK(value_of(b, "editor.font") == "14");
    ASTER_CHECK(value_of(a, "recent.doc") == "report.docx");
    ASTER_CHECK(value_of(b, "recent.doc") == "report.docx");
    ASTER_CHECK(value_of(a, "path.home") == "/home/devA");
    ASTER_CHECK(value_of(b, "path.home") == "<none>");
    ASTER_CHECK(value_of(b, "printer.default") == "HP-LaserJet");
    ASTER_CHECK(value_of(a, "printer.default") == "<none>");

    // 再次交换必须是幂等的（无新变更、无新快照）
    const std::size_t snaps_a = a.snapshot_count();
    const std::size_t snaps_b = b.snapshot_count();
    const auto again = server.handle(post_prefs(a.export_user_bundle()), 2010);
    ASTER_CHECK(again.status == 200);
    const auto applied_again = client.apply_response(again, 2010);
    ASTER_CHECK(applied_again.has_value() && applied_again.value() == 0);
    ASTER_CHECK(a.snapshot_count() == snaps_a && b.snapshot_count() == snaps_b);
}

void test_tombstones_and_rejection() {
    TempDir dir{"reject"};
    sync::PrefsDatabase a{(dir.path / "a.db").string(), "devA"};
    sync::PrefsDatabase b{(dir.path / "b.db").string(), "devB"};
    ASTER_CHECK(a.load().has_value() && b.load().has_value());
    ASTER_CHECK(a.set("editor.font", "14", hlc(1000, "devA"), sync::PrefScope::User).value());
    ASTER_CHECK(a.remove("editor.font", hlc(1010, "devA")).value());

    sync::PrefsSyncExchange server(&b);
    sync::PrefsSyncExchange client(&a);
    const auto resp = server.handle(post_prefs(a.export_user_bundle()), 2000);
    ASTER_CHECK(resp.status == 200);
    ASTER_CHECK(client.apply_response(resp, 2000).value() == 0);
    ASTER_CHECK(tombstoned(b, "editor.font"));

    // 非 POST / 损坏 JSON / 含 device 作用域 / 重复 key 的请求必须被拒绝且原子无副作用
    const std::string before = b.export_user_bundle();
    auto get = post_prefs(before);
    get.method = sync::HttpMethod::Get;
    ASTER_CHECK(server.handle(get, 2100).status == 400);
    ASTER_CHECK(server.handle(post_prefs("{broken"), 2100).status == 400);
    ASTER_CHECK(server.handle(post_prefs(
        R"({"schema":1,"entries":[{"key":"p","value":"x","tombstone":false,)"
        R"("clock":{"wallMs":1,"counter":0,"node":"devA"},"scope":"device"}]})"), 2100).status == 400);
    ASTER_CHECK(server.handle(post_prefs(
        R"({"schema":1,"entries":[)"
        R"({"key":"p","value":"x","tombstone":false,"clock":{"wallMs":1,"counter":0,"node":"devA"}},)"
        R"({"key":"p","value":"y","tombstone":false,"clock":{"wallMs":2,"counter":0,"node":"devA"}}]})"),
        2100).status == 400);
    ASTER_CHECK(server.rejected() == 4);
    ASTER_CHECK(b.export_user_bundle() == before);

    // 无数据库 / 非 200 响应
    sync::PrefsSyncExchange no_db{nullptr};
    ASTER_CHECK(no_db.handle(post_prefs(before), 2200).status == 503);
    sync::HttpResponse bad;
    bad.status = 400;
    ASTER_CHECK(!client.apply_response(bad, 2200).has_value());
}

} // namespace

void register_sync_prefs_sync_tests() {
    ASTER_CASE("prefs sync: route and bidirectional convergence over one exchange",
               test_route_and_bidirectional_convergence);
    ASTER_CASE("prefs sync: tombstone propagation and atomic rejection",
               test_tombstones_and_rejection);
}
