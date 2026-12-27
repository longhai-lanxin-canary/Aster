#include "test_framework.hpp"

#include <aster/sync/http_message.hpp>

#include <string>

using namespace aster;

namespace {

void test_response_round_trip() {
    sync::HttpResponse resp;
    resp.status = 422;
    resp.reason = "Unprocessable Entity";
    resp.body = "{\"error\":\"checksum\"}";
    const auto decoded = sync::parse_http_response(resp.serialize());
    ASTER_CHECK(decoded.has_value());
    ASTER_CHECK(decoded->status == 422);
    ASTER_CHECK(decoded->reason == "Unprocessable Entity");
    ASTER_CHECK(decoded->content_type == "application/json");
    ASTER_CHECK(decoded->body == resp.body);
    ASTER_CHECK(decoded->serialize() == resp.serialize());
}

void test_response_rejects_malformed() {
    ASTER_CHECK(!sync::parse_http_response("no headers here").has_value());
    ASTER_CHECK(!sync::parse_http_response("HTTP/1.0 200 OK\r\n\r\n").has_value());
    ASTER_CHECK(!sync::parse_http_response("HTTP/1.1 2OO OK\r\n\r\n").has_value());
    ASTER_CHECK(!sync::parse_http_response("HTTP/1.1 200 OK\r\nBadHeader\r\n\r\n").has_value());
    ASTER_CHECK(!sync::parse_http_response(
        "HTTP/1.1 200 OK\r\nContent-Length: 4\r\n\r\n{}").has_value());
    ASTER_CHECK(!sync::parse_http_response(
        "HTTP/1.1 200 OK\r\nContent-Length: nan\r\n\r\n").has_value());
    ASTER_CHECK(sync::parse_http_response(
        "HTTP/1.1 409 Conflict\r\nContent-Length: 2\r\n\r\n{}").has_value());
    const auto err = sync::make_error(409, "Conflict", "single active session");
    const auto parsed = sync::parse_http_response(err.serialize());
    ASTER_CHECK(parsed.has_value());
    ASTER_CHECK(parsed->status == 409);
}

} // namespace

void register_sync_lan_tests() {
    ASTER_CASE("sync S3: HTTP response round-trip", test_response_round_trip);
    ASTER_CASE("sync S3: HTTP response rejects malformed messages", test_response_rejects_malformed);
}
