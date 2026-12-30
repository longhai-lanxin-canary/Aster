#include <aster/sync/prefs_db.hpp>

#include <aster/sync/json.hpp>

#include <filesystem>
#include <fstream>
#include <iterator>
#include <limits>
#include <map>
#include <optional>
#include <set>
#include <system_error>
#include <utility>

namespace aster::sync {
namespace {

using base::Error;
using base::ErrorCode;
using base::Result;

namespace fs = std::filesystem;

constexpr std::int64_t kPrefsSchema = 1;

fs::path db_path(const std::string& path) { return fs::path{path}; }

Result<void> write_atomic(const fs::path& target, std::string_view text) {
    std::error_code ec;
    if (!target.parent_path().empty()) {
        fs::create_directories(target.parent_path(), ec);
        if (ec) return Error::make(ErrorCode::Internal, "cannot create prefs directory");
    }
    fs::path tmp = target;
    tmp += ".aster-tmp";
    {
        std::ofstream out{tmp, std::ios::binary | std::ios::trunc};
        if (!out) return Error::make(ErrorCode::Internal, "cannot open prefs temp file");
        out.write(text.data(), static_cast<std::streamsize>(text.size()));
        out.flush();
        if (!out.good()) {
            out.close();
            std::error_code ignored;
            fs::remove(tmp, ignored);
            return Error::make(ErrorCode::Internal, "cannot write prefs temp file");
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
        return Error::make(ErrorCode::Internal, "cannot replace prefs file");
    }
    return {};
}

bool read_text(const fs::path& path, std::string& out) {
    std::ifstream in{path, std::ios::binary};
    if (!in) return false;
    out.assign(std::istreambuf_iterator<char>{in}, std::istreambuf_iterator<char>{});
    return in.good() || in.eof();
}

bool same_entry(const PrefEntry& a, const PrefEntry& b) {
    return a.key == b.key && a.value == b.value && a.tombstone == b.tombstone &&
           a.scope == b.scope && compare_hlc(a.clock, b.clock) == 0;
}

Json encode_entry(const PrefEntry& e) {
    Json clock = Json::object_value();
    clock.set("counter", Json::int_value(static_cast<std::int64_t>(e.clock.counter)));
    clock.set("node", Json::string_value(e.clock.node_id));
    clock.set("wallMs", Json::int_value(static_cast<std::int64_t>(e.clock.wall_ms)));

    Json j = Json::object_value();
    j.set("clock", std::move(clock));
    j.set("key", Json::string_value(e.key));
    j.set("scope", Json::string_value(e.scope == PrefScope::Device ? "device" : "user"));
    j.set("tombstone", Json::boolean_value(e.tombstone));
    j.set("value", Json::string_value(e.value));
    return j;
}

std::optional<std::int64_t> non_negative_int(const Json* node) {
    if (node == nullptr || node->type() != JsonType::Int || node->as_int() < 0) return std::nullopt;
    return node->as_int();
}

std::optional<PrefEntry> decode_entry(const Json& j, bool with_scope) {
    if (j.type() != JsonType::Object) return std::nullopt;
    const Json* key = j.find("key");
    const Json* value = j.find("value");
    const Json* tombstone = j.find("tombstone");
    const Json* clock = j.find("clock");
    if (key == nullptr || key->type() != JsonType::Str || key->as_string().empty()) {
        return std::nullopt;
    }
    if (value == nullptr || value->type() != JsonType::Str) return std::nullopt;
    if (tombstone == nullptr || tombstone->type() != JsonType::Bool) return std::nullopt;
    if (clock == nullptr || clock->type() != JsonType::Object) return std::nullopt;

    const auto wall = non_negative_int(clock->find("wallMs"));
    const auto counter = non_negative_int(clock->find("counter"));
    const Json* node = clock->find("node");
    if (!wall || !counter || node == nullptr || node->type() != JsonType::Str ||
        node->as_string().empty()) {
        return std::nullopt;
    }
    if (static_cast<std::uint64_t>(*counter) >
        static_cast<std::uint64_t>(std::numeric_limits<std::uint32_t>::max())) {
        return std::nullopt;
    }

    PrefEntry e;
    e.key = key->as_string();
    e.value = value->as_string();
    e.tombstone = tombstone->as_bool();
    e.clock.wall_ms = static_cast<std::uint64_t>(*wall);
    e.clock.counter = static_cast<std::uint32_t>(*counter);
    e.clock.node_id = node->as_string();

    if (with_scope) {
        const Json* scope = j.find("scope");
        if (scope == nullptr || scope->type() != JsonType::Str) return std::nullopt;
        if (scope->as_string() == "user") {
            e.scope = PrefScope::User;
        } else if (scope->as_string() == "device") {
            e.scope = PrefScope::Device;
        } else {
            return std::nullopt;
        }
    } else {
        // 互换包只允许 user 作用域：伪装成 device 的条目必须拒绝，
        // 防止远端把本机专属设置（路径、打印机等）诱导成可同步的 user 设置。
        if (const Json* scope = j.find("scope"); scope != nullptr) {
            if (scope->type() != JsonType::Str || scope->as_string() != "user") {
                return std::nullopt;
            }
        }
        e.scope = PrefScope::User;
    }
    return e;
}

std::string encode_state(const PrefsStore& store, const std::vector<PrefsSnapshot>& snapshots) {
    Json entries = Json::array_value();
    for (const auto& [key, entry] : store.entries()) {
        (void)key;
        entries.push(encode_entry(entry));
    }
    Json history = Json::array_value();
    for (const auto& snap : snapshots) {
        Json list = Json::array_value();
        for (const auto& entry : snap.entries) list.push(encode_entry(entry));
        Json item = Json::object_value();
        item.set("at", Json::int_value(snap.at_ms));
        item.set("entries", std::move(list));
        history.push(std::move(item));
    }
    Json root = Json::object_value();
    root.set("entries", std::move(entries));
    root.set("history", std::move(history));
    root.set("schema", Json::int_value(kPrefsSchema));
    return root.encode();
}

} // namespace

PrefsDatabase::PrefsDatabase(std::string path, std::string device_id)
    : path_(std::move(path)), device_id_(std::move(device_id)) {}

Result<void> PrefsDatabase::load() {
    store_.replace({});
    snapshots_.clear();

    const fs::path path = db_path(path_);
    std::error_code ec;
    if (!fs::exists(path, ec)) return {};

    std::string text;
    if (!read_text(path, text)) {
        return Error::make(ErrorCode::Internal, "cannot read prefs database");
    }
    const auto parsed = Json::parse(text);
    if (!parsed || parsed->type() != JsonType::Object) {
        return Error::make(ErrorCode::CorruptData, "prefs database is not a JSON object");
    }
    const Json* schema = parsed->find("schema");
    if (schema == nullptr || schema->type() != JsonType::Int || schema->as_int() != kPrefsSchema) {
        return Error::make(ErrorCode::CorruptData, "unsupported prefs database schema");
    }
    const Json* entries = parsed->find("entries");
    if (entries == nullptr || entries->type() != JsonType::Array) {
        return Error::make(ErrorCode::CorruptData, "prefs database has no entries array");
    }
    std::map<std::string, PrefEntry, std::less<>> restored;
    for (const auto& item : entries->as_array()) {
        auto entry = decode_entry(item, true);
        if (!entry) return Error::make(ErrorCode::CorruptData, "malformed prefs entry");
        if (!restored.emplace(entry->key, std::move(*entry)).second) {
            return Error::make(ErrorCode::CorruptData, "duplicate prefs entry");
        }
    }
    store_.replace(std::move(restored));

    if (const Json* history = parsed->find("history"); history != nullptr) {
        if (history->type() != JsonType::Array) {
            return Error::make(ErrorCode::CorruptData, "malformed prefs history");
        }
        for (const auto& item : history->as_array()) {
            if (item.type() != JsonType::Object) {
                return Error::make(ErrorCode::CorruptData, "malformed prefs snapshot");
            }
            const auto at = non_negative_int(item.find("at"));
            const Json* list = item.find("entries");
            if (!at || list == nullptr || list->type() != JsonType::Array) {
                return Error::make(ErrorCode::CorruptData, "malformed prefs snapshot");
            }
            PrefsSnapshot snap;
            snap.at_ms = *at;
            for (const auto& ej : list->as_array()) {
                auto entry = decode_entry(ej, true);
                if (!entry) return Error::make(ErrorCode::CorruptData, "malformed snapshot entry");
                snap.entries.push_back(std::move(*entry));
            }
            snapshots_.push_back(std::move(snap));
        }
    }
    return {};
}

Result<void> PrefsDatabase::save() const {
    return write_atomic(db_path(path_), encode_state(store_, snapshots_));
}

void PrefsDatabase::push_snapshot(const std::map<std::string, PrefEntry, std::less<>>& before,
                                  std::int64_t at_ms) {
    if (!snapshots_.empty() && snapshots_.back().at_ms == at_ms) {
        return;  // 同一毫秒保留更早的状态
    }
    PrefsSnapshot snap;
    snap.at_ms = at_ms;
    snap.entries.reserve(before.size());
    for (const auto& [key, entry] : before) {
        (void)key;
        snap.entries.push_back(entry);
    }
    snapshots_.push_back(std::move(snap));
    (void)prune_snapshots(at_ms);
}

Result<bool> PrefsDatabase::set(std::string key, std::string value, Hlc clock, PrefScope scope) {
    if (key.empty() || clock.node_id.empty()) {
        return Error::make(ErrorCode::InvalidArgument, "prefs key and clock node are required");
    }
    const std::int64_t at_ms = static_cast<std::int64_t>(clock.wall_ms);
    const auto before = store_.entries();
    if (!store_.set(std::move(key), std::move(value), std::move(clock), scope)) return false;
    push_snapshot(before, at_ms);
    const auto saved = save();
    if (!saved) return saved.error();
    return true;
}

Result<bool> PrefsDatabase::remove(std::string key, Hlc clock) {
    if (key.empty() || clock.node_id.empty()) {
        return Error::make(ErrorCode::InvalidArgument, "prefs key and clock node are required");
    }
    const std::int64_t at_ms = static_cast<std::int64_t>(clock.wall_ms);
    const auto before = store_.entries();
    if (!store_.remove(std::move(key), std::move(clock))) return false;
    push_snapshot(before, at_ms);
    const auto saved = save();
    if (!saved) return saved.error();
    return true;
}

Result<bool> PrefsDatabase::merge_remote(const PrefEntry& entry, std::int64_t now_ms) {
    if (entry.key.empty() || entry.scope != PrefScope::User) return false;
    const auto before = store_.entries();
    const auto existing = store_.get(entry.key);
    const bool accepted = store_.merge_remote(entry);
    if (!accepted) return false;
    if (existing && same_entry(*existing, entry)) return false;
    push_snapshot(before, now_ms);
    const auto saved = save();
    if (!saved) return saved.error();
    return true;
}

Result<std::size_t> PrefsDatabase::rollback(std::int64_t at_ms, std::int64_t now_ms) {
    const PrefsSnapshot* chosen = nullptr;
    for (const auto& snap : snapshots_) {
        if (snap.at_ms <= at_ms && (chosen == nullptr || snap.at_ms > chosen->at_ms)) {
            chosen = &snap;
        }
    }
    if (chosen == nullptr) {
        return Error::make(ErrorCode::NotFound, "no prefs snapshot at or before the requested time");
    }

    std::map<std::string, PrefEntry, std::less<>> result;
    std::map<std::string, bool, std::less<>> in_snapshot;
    std::uint32_t counter = 0;
    std::size_t restored = 0;

    for (const auto& current : store_.entries()) {
        if (current.second.scope == PrefScope::Device) {
            result.emplace(current.first, current.second);  // device 作用域不参与回滚
        }
    }
    for (const auto& entry : chosen->entries) {
        if (entry.scope != PrefScope::User) continue;
        PrefEntry restored_entry = entry;
        restored_entry.clock = Hlc{static_cast<std::uint64_t>(now_ms), counter++, device_id_};
        in_snapshot.emplace(entry.key, true);
        result.insert_or_assign(restored_entry.key, std::move(restored_entry));
        ++restored;
    }
    // 快照之后新增的 user 条目：回滚即删除，用墓碑让删除继续传播
    for (const auto& current : store_.entries()) {
        if (current.second.scope != PrefScope::User) continue;
        if (in_snapshot.contains(current.first)) continue;
        PrefEntry tomb = current.second;
        tomb.value.clear();
        tomb.tombstone = true;
        tomb.clock = Hlc{static_cast<std::uint64_t>(now_ms), counter++, device_id_};
        result.insert_or_assign(tomb.key, std::move(tomb));
    }

    store_.replace(std::move(result));
    (void)prune_snapshots(now_ms);
    const auto saved = save();
    if (!saved) return saved.error();
    return restored;
}

std::string PrefsDatabase::export_user_bundle() const {
    Json entries = Json::array_value();
    for (const auto& entry : store_.export_user()) entries.push(encode_entry(entry));
    Json root = Json::object_value();
    root.set("entries", std::move(entries));
    root.set("schema", Json::int_value(kPrefsSchema));
    return root.encode();
}

Result<std::size_t> PrefsDatabase::import_user_bundle(std::string_view text, std::int64_t now_ms) {
    const auto parsed = Json::parse(text);
    if (!parsed || parsed->type() != JsonType::Object) {
        return Error::make(ErrorCode::CorruptData, "prefs bundle is not a JSON object");
    }
    const Json* schema = parsed->find("schema");
    if (schema == nullptr || schema->type() != JsonType::Int || schema->as_int() != kPrefsSchema) {
        return Error::make(ErrorCode::CorruptData, "unsupported prefs bundle schema");
    }
    const Json* list = parsed->find("entries");
    if (list == nullptr || list->type() != JsonType::Array) {
        return Error::make(ErrorCode::CorruptData, "prefs bundle has no entries array");
    }
    std::vector<PrefEntry> incoming;
    std::set<std::string, std::less<>> seen;
    for (const auto& item : list->as_array()) {
        auto entry = decode_entry(item, false);
        if (!entry) return Error::make(ErrorCode::CorruptData, "malformed prefs bundle entry");
        if (!seen.insert(entry->key).second) {
            return Error::make(ErrorCode::CorruptData, "duplicate key in prefs bundle");
        }
        incoming.push_back(std::move(*entry));
    }

    const auto before = store_.entries();
    std::size_t changed = 0;
    for (const auto& entry : incoming) {
        const auto existing = store_.get(entry.key);
        if (existing && same_entry(*existing, entry)) continue;
        if (store_.merge_remote(entry)) ++changed;
    }
    if (changed == 0) return 0;
    push_snapshot(before, now_ms);
    const auto saved = save();
    if (!saved) return saved.error();
    return changed;
}

std::size_t PrefsDatabase::prune_snapshots(std::int64_t now_ms) {
    std::size_t removed = 0;
    std::vector<PrefsSnapshot> kept;
    kept.reserve(snapshots_.size());
    for (auto& snap : snapshots_) {
        if (now_ms >= snap.at_ms && now_ms - snap.at_ms > kPrefsRollbackWindowMs) {
            ++removed;
        } else {
            kept.push_back(std::move(snap));
        }
    }
    snapshots_ = std::move(kept);
    return removed;
}

} // namespace aster::sync
