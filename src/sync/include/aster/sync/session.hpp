#pragma once

#include <aster/base/export.hpp>

#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace aster::sync {

enum class SessionError {
    Ok,
    Conflict,           ///< 409：一次只允许一个活动会话
    Unauthorized,       ///< 401：token 与块哈希不匹配
    BadRequest,         ///< 400
    ChecksumMismatch,   ///< 422：内容 SHA-256 与声明不符
    NoActiveSession,
    UnknownHash,
};

inline constexpr int session_error_status(SessionError e) noexcept {
    switch (e) {
        case SessionError::Ok: return 200;
        case SessionError::Conflict: return 409;
        case SessionError::Unauthorized: return 401;
        case SessionError::BadRequest: return 400;
        case SessionError::ChecksumMismatch: return 422;
        case SessionError::NoActiveSession: return 409;
        case SessionError::UnknownHash: return 404;
    }
    return 500;
}

/// 确定性逐块 token：sha256(sessionId + ":" + hash) 的前 16 位十六进制。
/// 不用随机数，保证三平台产生完全一致的协议输出（U1）。
ASTER_API std::string chunk_token(std::string_view session_id, std::string_view hash);

/// 单会话块交换状态机：prepare → 逐块接收 → cancel / 断线续传
class ASTER_API SyncSession {
public:
    SessionError prepare(std::string_view session_id,
                         const std::vector<std::string>& hashes);
    bool has_active() const noexcept { return active_; }
    std::string_view session_id() const noexcept { return session_id_; }
    std::vector<std::string> tickets() const;
    std::optional<std::string> token_for(std::string_view hash) const;

    /// content_sha256 为接收端实际计算出的块摘要；不一致即整会话拒绝（422）
    SessionError receive_chunk(std::string_view hash, std::string_view token,
                               std::string_view content_sha256);

    /// 断线后仅返回缺失块，用于 resume
    std::vector<std::string> missing() const;
    bool cancel() noexcept;
    std::size_t received_count() const noexcept { return received_.size(); }

private:
    bool active_{false};
    std::string session_id_;
    std::map<std::string, std::string, std::less<>> tickets_;
    std::set<std::string, std::less<>> received_;
};

} // namespace aster::sync
