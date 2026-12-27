#include <aster/sync/session.hpp>

#include <aster/base/sha256.hpp>

#include <utility>

namespace aster::sync {

std::string chunk_token(std::string_view session_id, std::string_view hash) {
    const std::string seed = std::string{session_id} + ":" + std::string{hash};
    return base::sha256(seed).hex().substr(0, 16);
}

SessionError SyncSession::prepare(std::string_view session_id,
                                  const std::vector<std::string>& hashes) {
    if (session_id.empty()) return SessionError::BadRequest;
    if (active_) {
        // 同一会话的幂等重试不算冲突
        return session_id_ == session_id ? SessionError::Ok : SessionError::Conflict;
    }
    tickets_.clear();
    received_.clear();
    for (const auto& hash : hashes) {
        if (hash.empty()) return SessionError::BadRequest;
        tickets_.insert_or_assign(hash, chunk_token(session_id, hash));
    }
    session_id_ = std::string{session_id};
    active_ = true;
    return SessionError::Ok;
}

std::vector<std::string> SyncSession::tickets() const {
    std::vector<std::string> out;
    for (const auto& [hash, token] : tickets_) {
        (void)token;
        out.push_back(hash);
    }
    return out;
}

std::optional<std::string> SyncSession::token_for(std::string_view hash) const {
    const auto it = tickets_.find(hash);
    return it == tickets_.end() ? std::nullopt : std::optional<std::string>{it->second};
}

SessionError SyncSession::receive_chunk(std::string_view hash, std::string_view token,
                                        std::string_view content_sha256) {
    if (!active_) return SessionError::NoActiveSession;
    const auto it = tickets_.find(hash);
    if (it == tickets_.end()) return SessionError::UnknownHash;
    if (it->second != token) return SessionError::Unauthorized;
    if (content_sha256 != hash) return SessionError::ChecksumMismatch;
    received_.insert(std::string{hash});
    return SessionError::Ok;
}

std::vector<std::string> SyncSession::missing() const {
    std::vector<std::string> out;
    for (const auto& [hash, token] : tickets_) {
        (void)token;
        if (received_.count(hash) == 0) out.push_back(hash);
    }
    return out;
}

bool SyncSession::cancel() noexcept {
    if (!active_) return false;
    active_ = false;
    session_id_.clear();
    tickets_.clear();
    received_.clear();
    return true;
}

} // namespace aster::sync
