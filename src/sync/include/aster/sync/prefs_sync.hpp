#pragma once

#include <aster/base/export.hpp>
#include <aster/base/result.hpp>
#include <aster/sync/http_message.hpp>
#include <aster/sync/prefs_db.hpp>

#include <cstddef>
#include <cstdint>

namespace aster::sync {

/// 偏好同步的纯逻辑层（零 socket / 零 TLS），挂载在 POST /api/aster/v1/prefs-sync。
///
/// 一次往返即双向收敛：请求体是本机的 user-scope bundle（含墓碑），服务端按字段级 HLC LWW
/// 原子合并后返回自身的 user-scope bundle，客户端再按同样规则合并。device 作用域条目
/// 永不进入请求或响应，也永不参与合并（ADR-016）。
/// 传输保密与身份认证由 ADR-017 的平台原生 mTLS 后端负责，本类不感知传输介质。
class ASTER_API PrefsSyncExchange {
public:
    explicit PrefsSyncExchange(PrefsDatabase* db) noexcept : db_(db) {}

    /// 服务端处理：200 返回本机 user bundle；非法请求返回 400 且不改动数据库。
    HttpResponse handle(const HttpRequest& request, std::int64_t now_ms);

    /// 客户端处理响应：导入对端 user bundle，返回实际变更字段数。
    base::Result<std::size_t> apply_response(const HttpResponse& response,
                                             std::int64_t now_ms) const;

    std::size_t requests() const noexcept { return requests_; }
    std::size_t applied() const noexcept { return applied_; }
    std::size_t rejected() const noexcept { return rejected_; }

private:
    PrefsDatabase* db_{nullptr};
    std::size_t requests_{0};
    std::size_t applied_{0};
    std::size_t rejected_{0};
};

} // namespace aster::sync
