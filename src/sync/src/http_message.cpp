#include <aster/sync/http_message.hpp>

#include <aster/sync/json.hpp>
#include <aster/sync/protocol.hpp>

#include <cctype>
#include <utility>

namespace aster::sync {
namespace {

std::string lower(std::string_view s) {
    std::string out;
    out.reserve(s.size());
    for (const char c : s) out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
    return out;
}

std::string_view trim(std::string_view s) noexcept {
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t')) s.remove_prefix(1);
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t')) s.remove_suffix(1);
    return s;
}

} // namespace

std::string HttpResponse::serialize() const {
    std::string out = "HTTP/1.1 " + std::to_string(status) + " " + reason + "\r\n";
    out += "Content-Type: " + content_type + "\r\n";
    out += "Content-Length: " + std::to_string(body.size()) + "\r\n";
    out += "Connection: close\r\n\r\n";
    out += body;
    return out;
}

std::optional<HttpRequest> parse_http_request(std::string_view raw) {
    const std::size_t header_end = raw.find("\r\n\r\n");
    if (header_end == std::string_view::npos) return std::nullopt;
    const std::string_view head = raw.substr(0, header_end);
    const std::size_t line_end = head.find("\r\n");
    if (line_end == std::string_view::npos) return std::nullopt;

    HttpRequest req;
    const std::string_view request_line = head.substr(0, line_end);
    const std::size_t sp1 = request_line.find(' ');
    if (sp1 == std::string_view::npos) return std::nullopt;
    const std::size_t sp2 = request_line.find(' ', sp1 + 1);
    if (sp2 == std::string_view::npos) return std::nullopt;
    const std::string_view method = request_line.substr(0, sp1);
    const std::string_view target = request_line.substr(sp1 + 1, sp2 - sp1 - 1);
    const std::string_view version = request_line.substr(sp2 + 1);
    if (version != "HTTP/1.1") return std::nullopt;
    if (method == "POST") req.method = HttpMethod::Post;
    else if (method == "GET") req.method = HttpMethod::Get;
    else return std::nullopt;

    const std::size_t q = target.find('?');
    req.path = std::string{target.substr(0, q)};
    if (q != std::string_view::npos) req.query = std::string{target.substr(q + 1)};

    std::size_t pos = line_end + 2;
    while (pos < head.size()) {
        const std::size_t end = head.find("\r\n", pos);
        const std::string_view line = head.substr(pos, end == std::string_view::npos
                                                           ? std::string_view::npos : end - pos);
        const std::size_t colon = line.find(':');
        if (colon == std::string_view::npos) return std::nullopt;
        req.headers.insert_or_assign(lower(line.substr(0, colon)),
                                     std::string{trim(line.substr(colon + 1))});
        if (end == std::string_view::npos) break;
        pos = end + 2;
    }
    req.body = std::string{raw.substr(header_end + 4)};
    if (req.body.size() > kMaxJsonBody) return std::nullopt;
    return req;
}

std::optional<HttpResponse> parse_http_response(std::string_view raw) {
    const std::size_t header_end = raw.find("\r\n\r\n");
    if (header_end == std::string_view::npos) return std::nullopt;
    const std::string_view head = raw.substr(0, header_end);
    const std::size_t line_end = head.find("\r\n");
    if (line_end == std::string_view::npos) return std::nullopt;
    const std::string_view status_line = head.substr(0, line_end);
    const std::size_t sp1 = status_line.find(' ');
    if (sp1 == std::string_view::npos || status_line.substr(0, sp1) != "HTTP/1.1") return std::nullopt;
    const std::size_t sp2 = status_line.find(' ', sp1 + 1);
    if (sp2 == std::string_view::npos) return std::nullopt;
    const std::string_view status_text = status_line.substr(sp1 + 1, sp2 - sp1 - 1);
    if (status_text.empty()) return std::nullopt;
    int status = 0;
    for (const char c : status_text) {
        if (c < '0' || c > '9') return std::nullopt;
        status = status * 10 + (c - '0');
        if (status > 999) return std::nullopt;
    }
    HttpResponse resp;
    resp.status = status;
    resp.reason = std::string{status_line.substr(sp2 + 1)};
    std::size_t length = 0;
    bool have_length = false;
    std::size_t pos = line_end + 2;
    while (pos < head.size()) {
        const std::size_t end = head.find("\r\n", pos);
        const std::string_view line = head.substr(pos, end == std::string_view::npos
                                                           ? std::string_view::npos : end - pos);
        const std::size_t colon = line.find(':');
        if (colon == std::string_view::npos) return std::nullopt;
        const std::string key = lower(line.substr(0, colon));
        const std::string_view value = trim(line.substr(colon + 1));
        if (key == "content-type") resp.content_type = std::string{value};
        if (key == "content-length") {
            for (const char c : value) {
                if (c < '0' || c > '9') return std::nullopt;
                length = length * 10u + static_cast<std::size_t>(c - '0');
                if (length > kMaxJsonBody) return std::nullopt;
            }
            have_length = true;
        }
        if (end == std::string_view::npos) break;
        pos = end + 2;
    }
    const std::string_view body = raw.substr(header_end + 4);
    if (body.size() > kMaxJsonBody || (have_length && body.size() != length)) return std::nullopt;
    resp.body = std::string{body};
    return resp;
}

std::string_view route_path(ApiRoute route) noexcept {
    switch (route) {
        case ApiRoute::Info: return "/api/aster/v1/info";
        case ApiRoute::Register: return "/api/aster/v1/register";
        case ApiRoute::PrepareSync: return "/api/aster/v1/prepare-sync";
        case ApiRoute::Chunk: return "/api/aster/v1/chunk";
        case ApiRoute::Cancel: return "/api/aster/v1/cancel";
        case ApiRoute::PrefsSync: return "/api/aster/v1/prefs-sync";
        case ApiRoute::Unknown: return "";
    }
    return "";
}

ApiRoute match_route(const HttpRequest& request) noexcept {
    if (request.path == route_path(ApiRoute::Info)) return ApiRoute::Info;
    if (request.path == route_path(ApiRoute::Register)) return ApiRoute::Register;
    if (request.path == route_path(ApiRoute::PrepareSync)) return ApiRoute::PrepareSync;
    if (request.path == route_path(ApiRoute::Chunk)) return ApiRoute::Chunk;
    if (request.path == route_path(ApiRoute::Cancel)) return ApiRoute::Cancel;
    if (request.path == route_path(ApiRoute::PrefsSync)) return ApiRoute::PrefsSync;
    return ApiRoute::Unknown;
}

std::string_view query_param(std::string_view query, std::string_view key) noexcept {
    std::size_t pos = 0;
    while (pos < query.size()) {
        const std::size_t amp = query.find('&', pos);
        const std::size_t end = amp == std::string_view::npos ? query.size() : amp;
        const std::string_view part = query.substr(pos, end - pos);
        const std::size_t eq = part.find('=');
        if (eq != std::string_view::npos && part.substr(0, eq) == key) {
            return part.substr(eq + 1);
        }
        if (amp == std::string_view::npos) break;
        pos = amp + 1;
    }
    return {};
}

HttpResponse make_error(int status, std::string_view reason, std::string_view message) {
    Json body = Json::object_value();
    body.set("error", Json::string_value(std::string{message}));
    body.set("status", Json::int_value(static_cast<std::int64_t>(status)));
    HttpResponse resp;
    resp.status = status;
    resp.reason = std::string{reason};
    resp.body = body.encode();
    return resp;
}

} // namespace aster::sync
