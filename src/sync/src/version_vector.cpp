#include <aster/sync/version_vector.hpp>

#include <utility>

namespace aster::sync {

VersionRelation compare_versions(const VersionVector& a, const VersionVector& b) noexcept {
    bool a_greater = false;
    bool b_greater = false;
    for (const auto& [key, value] : a) {
        const auto it = b.find(key);
        const std::uint64_t other = it == b.end() ? 0u : it->second;
        if (value > other) a_greater = true;
        else if (value < other) b_greater = true;
    }
    for (const auto& [key, value] : b) {
        if (a.find(key) == a.end() && value > 0u) b_greater = true;
    }
    if (a_greater && b_greater) return VersionRelation::Concurrent;
    if (a_greater) return VersionRelation::Dominates;
    if (b_greater) return VersionRelation::DominatedBy;
    return VersionRelation::Equal;
}

ConflictResolution resolve_sync(const VersionVector& local, const VersionVector& remote,
                               std::string_view local_hash, std::string_view remote_hash) noexcept {
    if (local_hash == remote_hash) return ConflictResolution::FastForward;
    switch (compare_versions(local, remote)) {
        case VersionRelation::DominatedBy: return ConflictResolution::AdoptRemote;
        case VersionRelation::Dominates: return ConflictResolution::KeepLocal;
        case VersionRelation::Equal: return ConflictResolution::FastForward;
        case VersionRelation::Concurrent: return ConflictResolution::PreserveBoth;
    }
    return ConflictResolution::PreserveBoth;
}

VersionVector advance(VersionVector v, std::string_view device_id) noexcept {
    auto it = v.find(device_id);
    if (it == v.end()) {
        v.emplace(std::string{device_id}, 1u);
    } else {
        ++it->second;
    }
    return v;
}

} // namespace aster::sync
