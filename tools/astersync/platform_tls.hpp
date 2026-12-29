#pragma once

// ADR-017: platform-native TLS + OS keystore, SYNC process only.
// Nothing in the document CORE includes this header; the contract itself
// (TLS 1.3, ECDSA P-256, SPKI SHA-256 pinning) lives in <aster/sync/tls_policy.hpp>.

#include "lan_socket.hpp"

#include <aster/sync/tls_policy.hpp>

#include <memory>
#include <string>
#include <string_view>

namespace aster::sync::platform {

/// 由平台原生 TLS + OS 密钥库产生的本机证书身份。
struct TlsIdentity {
    std::string device_id;
    std::string alias;
    std::string certificate_pem;  ///< 自签 ECDSA P-256 X.509 证书（PEM）
    std::string fingerprint;      ///< 证书 DER 的 SHA-256 十六进制
    std::string public_key_hash;  ///< 公钥 SPKI DER 的 SHA-256 十六进制（TOFU 钉扎值）
};

/// 已建立 mTLS 信道上的一条有界连接。不得比创建它的 Socket 存活更久。
class ITlsChannel {
public:
    virtual ~ITlsChannel() = default;

    virtual bool write_all(std::string_view bytes, std::string* error) = 0;

    /// 读取一条完整的 HTTP/1.1 消息（受 kMaxHttpMessageBytes 约束）。
    virtual std::string read_all(std::string* error) = 0;

    /// 对端公钥固定校验结果（Allow 或 FirstContact）。
    virtual TlsVerdict verdict() const noexcept = 0;
};

/// ADR-017 平台后端接口：只存在于 aster-sync（SYNC 类），CORE 不含任何 TLS 符号。
class ITlsBackend {
public:
    virtual ~ITlsBackend() = default;

    virtual std::string backend_name() const noexcept = 0;
    virtual std::string keystore_name() const noexcept = 0;

    /// 在原生密钥库中加载或创建持久化的 ECDSA P-256 身份；同一身份重复调用结果不变。
    virtual bool ensure_identity(std::string_view device_id, std::string_view alias,
                                 TlsIdentity* out, std::string* error) = 0;

    /// 在已通过 egress / 接口白名单检查的本地连接上执行 TLS 1.3 双向认证握手，
    /// 并按 TlsPeerPolicy 校验对端公钥固定；peer 输出已验证的对端身份。
    /// 返回空表示握手失败，error 含契约判定名（如 pin-mismatch / revoked）。
    virtual std::unique_ptr<ITlsChannel> client_handshake(const lan::Socket& socket,
                                                          const TlsPeerPolicy& policy,
                                                          TlsIdentity* peer,
                                                          std::string* error) = 0;
    virtual std::unique_ptr<ITlsChannel> server_handshake(const lan::Socket& socket,
                                                          const TlsPeerPolicy& policy,
                                                          TlsIdentity* peer,
                                                          std::string* error) = 0;
};

/// 返回当前平台的原生 TLS + 密钥库后端；keystore_dir 用于文件回退与测试隔离。
std::unique_ptr<ITlsBackend> make_tls_backend(std::string keystore_dir);

} // namespace aster::sync::platform
