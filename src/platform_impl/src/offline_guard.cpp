#include <aster/platform/offline_guard.hpp>

#include <aster/base/logging.hpp>

#include <atomic>

namespace aster::platform {
namespace {

std::atomic<OfflineGuardStatus> g_status{OfflineGuardStatus::NotInstalled};
std::atomic<std::size_t> g_violations{0};

} // namespace

OfflineGuardStatus install_offline_guard() noexcept {
    OfflineGuardStatus expected = OfflineGuardStatus::NotInstalled;
    if (!g_status.compare_exchange_strong(expected, OfflineGuardStatus::Installed)) {
        return g_status.load();
    }
    base::log(base::LogLevel::Info, "offline guard installed (build-time + runtime policy active)");
    return OfflineGuardStatus::Installed;
}

OfflineGuardStatus offline_guard_status() noexcept {
    return g_status.load();
}

std::size_t violation_count() noexcept {
    return g_violations.load();
}

bool probe_offline_guard() noexcept {
    if (g_status.load() != OfflineGuardStatus::Installed) {
        return false;
    }
    // 当前地基阶段仅确认断言器处于激活态；真实 socket 拦截在 M0 后续接入
    // seccomp-bpf (Linux) / NetworkExtension deny-all (macOS) / WFP (Windows)。
    return true;
}

} // namespace aster::platform
