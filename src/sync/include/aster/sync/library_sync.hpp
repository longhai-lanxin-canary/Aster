#pragma once

#include <aster/base/export.hpp>
#include <aster/base/result.hpp>
#include <aster/sync/bundle.hpp>
#include <aster/sync/version_vector.hpp>

#include <cstddef>
#include <cstdint>
#include <map>
#include <string>
#include <string_view>

namespace aster::sync {

/// 墓碑保留期：超过 90 天的删除记录可被清理（ADR-016）
inline constexpr std::int64_t kTombstoneRetentionMs = 90LL * 24 * 3600 * 1000;

inline constexpr std::string_view kSyncStateDir = ".aster-sync";
inline constexpr std::string_view kSyncStateFile = ".aster-sync/state.json";

enum class LibraryAction {
    AdoptRemote,     ///< 远端内容更新：过保真门禁后原子入库
    KeepLocal,       ///< 本地版本更新：保持本地文件不动
    ConflictCopy,    ///< 并发修改：保留本地，远端另存为冲突副本（绝不静默覆盖）
    NoChange,        ///< 内容一致：只合并版本向量
};

/// 同步库中的一份文档记录（按库内文件名标识）
struct LibraryEntry {
    std::string name;
    std::string sha256;
    VersionVector version;
    bool deleted{false};
    std::int64_t deleted_at_ms{0};
    std::int64_t updated_at_ms{0};
    std::string origin_device;
};

struct ApplyOutcome {
    LibraryAction action{LibraryAction::NoChange};
    std::string file_name;         ///< 目标文档的库内文件名
    std::string conflict_name;     ///< 冲突副本文件名（仅 ConflictCopy）
    std::string sha256;            ///< 远端内容哈希
    std::int64_t updated_at_ms{0};
};

/// 本地同步库：一个目录 + `.aster-sync/state.json`。
///
/// 只使用标准库文件系统与仓内 SHA-256 / OPC / 保真门禁，不创建任何 socket。
/// 落盘均为「临时文件 + rename」，状态更新只在文件成功入库之后发生。
class ASTER_API SyncLibrary {
public:
    explicit SyncLibrary(std::string root);

    const std::string& root() const noexcept { return root_; }

    /// 读取状态文件；文件不存在时为空库（成功），内容损坏时返回 CorruptData
    base::Result<void> load();

    /// 确定性写出状态文件（临时文件 + 原子替换）
    base::Result<void> save() const;

    const std::map<std::string, LibraryEntry, std::less<>>& entries() const noexcept {
        return entries_;
    }
    const LibraryEntry* find(std::string_view name) const noexcept;

    /// 记录一次本地内容修改：推进本设备计数器并更新状态（不写文档字节）
    base::Result<LibraryEntry> record_local_change(std::string_view name, std::string_view sha256,
                                                   std::string_view device, std::int64_t now_ms);

    /// 把远端载荷应用进本地库：版本向量判定 → 保真门禁 → 原子替换 / 冲突副本
    ///
    /// 保真门禁未通过（Dropped != 0 或整包覆盖不完整）时不写任何文件、不改状态。
    base::Result<ApplyOutcome> apply_bundle(const BundleView& bundle, std::string_view file_name,
                                            std::int64_t now_ms);

    /// 接收远端删除声明。
    /// 若本地修改更新（本地版本支配或并发于删除版本）则「修改胜出」，返回 false 且不动本地文件；
    /// 否则落 90 天墓碑、删除库内文件并返回 true。
    base::Result<bool> accept_remote_delete(std::string_view name,
                                            const VersionVector& remote_version,
                                            std::int64_t now_ms);

    /// 本地发起删除：落墓碑（版本向量推进），删除库内文件
    base::Result<void> record_local_delete(std::string_view name, std::string_view device,
                                           std::int64_t now_ms);

    /// 清理超过保留期的墓碑，返回清理数量
    std::size_t purge_tombstones(std::int64_t now_ms);

    /// 冲突副本命名：`<stem>.aster-conflict-<UTC yyyymmdd-hhmmss>-<device>.<ext>`
    static std::string conflict_name(std::string_view original, std::string_view device,
                                     std::int64_t now_ms);

private:
    std::string root_;
    std::map<std::string, LibraryEntry, std::less<>> entries_;
};

} // namespace aster::sync
