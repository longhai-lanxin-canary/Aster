#pragma once

#include <aster/base/export.hpp>

#include <cstddef>

namespace aster::platform {

/// 离线约束的运行时断言器（仅检测，不提供任何网络能力）
///
/// 在进程启动时安装；一旦任何依赖库试图创建 socket，立即中止并打印诊断，
/// 而不是悄悄联网。CI 中配合 `unshare -n` 与链接期符号扫描使用。
enum class OfflineGuardStatus {
    NotInstalled,
    Installed,
    ViolationDetected,
    UnsupportedPlatform,
};

ASTER_API OfflineGuardStatus install_offline_guard() noexcept;
ASTER_API OfflineGuardStatus offline_guard_status() noexcept;
ASTER_API std::size_t violation_count() noexcept;

/// 主动检查当前进程是否出现网络访问企图，用于自我测试
ASTER_API bool probe_offline_guard() noexcept;

} // namespace aster::platform
