#include <aster/sync/prefs_store.hpp>

#include <utility>

namespace aster::sync {

int compare_hlc(const Hlc& a, const Hlc& b) noexcept {
    if (a.wall_ms != b.wall_ms) return a.wall_ms < b.wall_ms ? -1 : 1;
    if (a.counter != b.counter) return a.counter < b.counter ? -1 : 1;
    if (a.node_id != b.node_id) return a.node_id < b.node_id ? -1 : 1;
    return 0;
}

bool PrefsStore::set(std::string key, std::string value, Hlc clock, PrefScope scope) {
    if (key.empty()) return false;
    auto it = entries_.find(key);
    if (it != entries_.end() && compare_hlc(clock, it->second.clock) < 0) return false;
    PrefEntry e;
    e.key = key;
    e.value = std::move(value);
    e.clock = std::move(clock);
    e.scope = scope;
    entries_.insert_or_assign(std::move(e.key), std::move(e));
    return true;
}

bool PrefsStore::merge_remote(const PrefEntry& entry) {
    if (entry.key.empty() || entry.scope != PrefScope::User) return false;
    return set(entry.key, entry.value, entry.clock, entry.scope);
}

std::optional<PrefEntry> PrefsStore::get(std::string_view key) const {
    const auto it = entries_.find(key);
    return it == entries_.end() ? std::nullopt : std::optional<PrefEntry>{it->second};
}

std::vector<PrefEntry> PrefsStore::export_user() const {
    std::vector<PrefEntry> out;
    for (const auto& [key, entry] : entries_) {
        (void)key;
        if (entry.scope == PrefScope::User) out.push_back(entry);
    }
    return out;
}

} // namespace aster::sync
