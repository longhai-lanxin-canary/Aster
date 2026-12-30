#include <aster/sync/prefs_sync.hpp>

#include <aster/sync/protocol.hpp>

#include <utility>

namespace aster::sync {

HttpResponse PrefsSyncExchange::handle(const HttpRequest& request, std::int64_t now_ms) {
    ++requests_;
    if (db_ == nullptr) {
        ++rejected_;
        return make_error(503, "Service Unavailable", "prefs database unavailable");
    }
    if (request.method != HttpMethod::Post || match_route(request) != ApiRoute::PrefsSync) {
        ++rejected_;
        return make_error(400, "Bad Request", "prefs-sync requires POST");
    }
    if (request.body.size() > kMaxJsonBody) {
        ++rejected_;
        return make_error(413, "Payload Too Large", "prefs bundle exceeds size limit");
    }
    auto applied = db_->import_user_bundle(request.body, now_ms);
    if (!applied) {
        ++rejected_;
        return make_error(400, "Bad Request", applied.error().message.c_str());
    }
    applied_ += applied.value();
    HttpResponse response;
    response.body = db_->export_user_bundle();
    return response;
}

base::Result<std::size_t> PrefsSyncExchange::apply_response(const HttpResponse& response,
                                                            std::int64_t now_ms) const {
    using base::Error;
    using base::ErrorCode;
    using base::Result;
    if (db_ == nullptr) {
        return Error::make(ErrorCode::Internal, "prefs database unavailable");
    }
    if (response.status != 200) {
        return Error::make(ErrorCode::InvalidArgument, "prefs-sync rejected by peer");
    }
    if (response.body.size() > kMaxJsonBody) {
        return Error::make(ErrorCode::CorruptData, "prefs bundle exceeds size limit");
    }
    return db_->import_user_bundle(response.body, now_ms);
}

} // namespace aster::sync
