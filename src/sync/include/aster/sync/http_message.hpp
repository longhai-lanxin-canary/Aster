#pragma once

#include <aster/base/export.hpp>

#include <map>
#include <optional>
#include <string>
#include <string_view>

namespace aster::sync {

enum class HttpMethod { Get, Post, Unknown };

enum class ApiRoute { Info, Register, PrepareSync, Chunk, Cancel, PrefsSync, Unknown };

/// LocalSend 风格 REST 消息的纯解析/构造层：不读写任何 socket、不启动服务器
struct HttpRequest {
    HttpMethod method{HttpMethod::Unknown};
    std::string path;      ///< 不含 query
    std::string query;
    std::map<std::string, std::string, std::less<>> headers;
    std::string body;
};

struct HttpResponse {
    int status{200};
    std::string reason{"OK"};
    std::string content_type{"application/json"};
    std::string body;
    std::string serialize() const;
};

ASTER_API std::optional<HttpRequest> parse_http_request(std::string_view raw);
/// 解析 HTTP/1.1 响应（S3 链路客户端用）；纯字符串层，不触碰任何 socket
ASTER_API std::optional<HttpResponse> parse_http_response(std::string_view raw);
ASTER_API ApiRoute match_route(const HttpRequest& request) noexcept;
ASTER_API std::string_view route_path(ApiRoute route) noexcept;
ASTER_API std::string_view query_param(std::string_view query, std::string_view key) noexcept;

/// 400 请求体超限、409 单会话冲突、422 校验失败
ASTER_API HttpResponse make_error(int status, std::string_view reason,
                                  std::string_view message);

} // namespace aster::sync
