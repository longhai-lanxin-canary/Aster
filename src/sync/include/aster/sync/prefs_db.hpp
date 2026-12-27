#pragma once

#include <aster/base/export.hpp>
#include <aster/base/result.hpp>
#include <aster/sync/prefs_store.hpp>

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace aster::sync {

/// 偏好回滚窗口：30 天内的自动快照可恢复
inline constexpr std::int64_t kPrefsRollbackWindowMs = 30LL * 24 * 3600 * 1000;

/// 一个自动快照：某次修改之前的全部条目（user + device）
struct PrefsSnapshot {
    std::int64_t at_ms{0};
    std::vector<PrefEntry> entries;
};

/// 持久化偏好数据库（`prefs.db`，确定性 JSON）+ 字段级 LWW + 30 天回滚。
///
/// 隐私边界：`device` 作用域条目（绝对路径、打印机等）只留在本机，`export_user_bundle()`
/// 与 `merge_remote()` 都拒绝它；快照/回滚也不会改动 `device` 作用域条目。
/// 每次本地修改或远端合并都会在修改前自动生成一个快照，并按 30 天窗口清理。
class ASTER_API PrefsDatabase {
public:
    PrefsDatabase(std::string path, std::string device_id);

    const std::string& path() const noexcept { return path_; }
    const std::string& device_id() const noexcept { return device_id_; }

    /// 读取数据库；文件不存在时为空库，损坏时返回 CorruptData
    base::Result<void> load();

    /// 确定性写出（临时文件 + 原子替换）
    base::Result<void> save() const;

    const PrefsStore& store() const noexcept { return store_; }
    const std::vector<PrefsSnapshot>& snapshots() const noexcept { return snapshots_; }
    std::size_t snapshot_count() const noexcept { return snapshots_.size(); }

    /// 本地写入：成功发生变更时先拍快照再落盘；返回 false 表示被更新的 HLC 拒绝（陈旧写入）
    base::Result<bool> set(std::string key, std::string value, Hlc clock, PrefScope scope);

    /// 本地删除（写墓碑，可随同步传播）；成功时先拍快照
    base::Result<bool> remove(std::string key, Hlc clock);

    /// 合并一条远端条目（只接受 user 作用域）；返回是否发生变更
    base::Result<bool> merge_remote(const PrefEntry& entry, std::int64_t now_ms);

    /// 回滚到 `at_ms` 之前最近的一个快照：只恢复 user 作用域条目，device 作用域保持不动；
    /// 恢复出的条目使用 `(now_ms, device_id)` 的新时钟，保证回滚结果在后续合并中生效；
    /// 快照不存在时返回 NotFound。返回恢复的 user 条目数。
    base::Result<std::size_t> rollback(std::int64_t at_ms, std::int64_t now_ms);

    /// 用户作用域条目的确定性互换格式（含墓碑，永不含 device 作用域）
    std::string export_user_bundle() const;

    /// 导入互换格式并逐条合并；先整体校验再原子应用，返回实际变更条数
    base::Result<std::size_t> import_user_bundle(std::string_view text, std::int64_t now_ms);

    /// 清理超过 30 天窗口的快照，返回清理数量
    std::size_t prune_snapshots(std::int64_t now_ms);

private:
    void push_snapshot(const std::map<std::string, PrefEntry, std::less<>>& before,
                       std::int64_t at_ms);

    std::string path_;
    std::string device_id_;
    PrefsStore store_;
    std::vector<PrefsSnapshot> snapshots_;
};

} // namespace aster::sync
