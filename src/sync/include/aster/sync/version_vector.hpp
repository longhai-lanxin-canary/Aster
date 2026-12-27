#pragma once

#include <aster/base/export.hpp>

#include <cstdint>
#include <map>
#include <string>
#include <string_view>

namespace aster::sync {

using VersionVector = std::map<std::string, std::uint64_t, std::less<>>;

enum class VersionRelation { Equal, Dominates, DominatedBy, Concurrent };

/// 版本向量偏序比较（Syncthing BEP 风格）
ASTER_API VersionRelation compare_versions(const VersionVector& a, const VersionVector& b) noexcept;

enum class ConflictResolution { FastForward, KeepLocal, AdoptRemote, PreserveBoth };

/// 结合内容哈希决定同步动作；并发且内容不同 → PreserveBoth（生成冲突副本，绝不静默覆盖）
ASTER_API ConflictResolution resolve_sync(const VersionVector& local,
                                          const VersionVector& remote,
                                          std::string_view local_hash,
                                          std::string_view remote_hash) noexcept;

/// 本地提交一次变更后推进自己的计数器
ASTER_API VersionVector advance(VersionVector v, std::string_view device_id) noexcept;

} // namespace aster::sync
