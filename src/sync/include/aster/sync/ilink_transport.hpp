#pragma once

#include <aster/base/export.hpp>
#include <aster/sync/protocol.hpp>

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace aster::sync {

/// 传输能力位（能力协商只用同一套字段，禁止平台专属 UI 状态）
struct LinkCapabilities {
    bool discovery{false};       ///< 可发现对端
    bool bulk{false};             ///< 可承载文档 CAS 块
    bool oob_auth{false};          ///< 可做带外指纹确认
    std::uint64_t max_payload{0};///< 单次消息上限（字节）
};

/// 统一传输契约：所有平台适配器实现同一接口，U1 协议在接口之上保持不变
class ASTER_API ILinkTransport {
public:
    virtual ~ILinkTransport() = default;
    virtual TransportKind kind() const noexcept = 0;
    virtual LinkCapabilities capabilities() const noexcept = 0;
    virtual bool open(std::string_view target) = 0;
    virtual std::string exchange(std::string_view request) = 0;
    virtual void close() noexcept = 0;
};

/// 内存态 Mock：S0 阶段用于状态机与协议一致性测试，不触碰任何网络 API
class ASTER_API MockLinkTransport final : public ILinkTransport {
public:
    explicit MockLinkTransport(TransportKind kind, LinkCapabilities caps);
    TransportKind kind() const noexcept override { return kind_; }
    LinkCapabilities capabilities() const noexcept override { return caps_; }
    bool open(std::string_view target) override;
    std::string exchange(std::string_view request) override;
    void close() noexcept override;

    bool is_open() const noexcept { return open_; }
    const std::vector<std::string>& exchanges() const noexcept { return exchanges_; }

private:
    TransportKind kind_;
    LinkCapabilities caps_;
    bool open_{false};
    std::vector<std::string> exchanges_;
};

} // namespace aster::sync
