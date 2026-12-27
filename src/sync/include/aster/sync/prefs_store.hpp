#pragma once

#include <aster/base/export.hpp>

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace aster::sync {

/// 混合逻辑时钟：不依赖设备间时钟同步，node_id 做确定性平局裁决
struct Hlc {
    std::uint64_t wall_ms{0};
    std::uint32_t counter{0};
    std::string node_id;
};

/// a < b 返回 -1，a > b 返回 1，相等返回 0
ASTER_API int compare_hlc(const Hlc& a, const Hlc& b) noexcept;

enum class PrefScope { User, Device };

struct PrefEntry {
    std::string key;
    std::string value;
    Hlc clock;
    bool tombstone{false};
    PrefScope scope{PrefScope::User};
};

/// 偏好存储：字段级 LWW + HLC；device 作用域条目永不导出，保证隐私边界
class ASTER_API PrefsStore {
public:
    bool set(std::string key, std::string value, Hlc clock, PrefScope scope);
    bool merge_remote(const PrefEntry& entry);
    /// 删除：写入墓碑（值清空、tombstone=true），使删除可以随同步传播
    bool remove(std::string key, Hlc clock);
    std::optional<PrefEntry> get(std::string_view key) const;
    std::vector<PrefEntry> export_user() const;
    std::size_t size() const noexcept { return entries_.size(); }
    const std::map<std::string, PrefEntry, std::less<>>& entries() const noexcept {
        return entries_;
    }
    /// 整表替换（仅供 prefs.db 回滚恢复快照使用，不走 LWW）
    void replace(std::map<std::string, PrefEntry, std::less<>> entries);

private:
    std::map<std::string, PrefEntry, std::less<>> entries_;
};

} // namespace aster::sync
