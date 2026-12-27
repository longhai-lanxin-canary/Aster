#include <aster/sync/ilink_transport.hpp>

#include <utility>

namespace aster::sync {

MockLinkTransport::MockLinkTransport(TransportKind kind, LinkCapabilities caps)
    : kind_(kind), caps_(caps) {}

bool MockLinkTransport::open(std::string_view target) {
    if (target.empty()) return false;
    open_ = true;
    return true;
}

std::string MockLinkTransport::exchange(std::string_view request) {
    if (!open_) return {};
    exchanges_.emplace_back(request);
    // 回显请求体，用于验证协议编码在传输边界上不改变
    return std::string{request};
}

void MockLinkTransport::close() noexcept { open_ = false; }

} // namespace aster::sync
