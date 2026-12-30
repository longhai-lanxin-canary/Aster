#pragma once

// ADR-014 / ADR-017: Bluetooth Classic RFCOMM out-of-band bootstrap.
// Only the opt-in aster-sync process (SYNC class) uses the RFCOMM socket;
// the negotiation state machine itself lives in the CORE-safe oob_pairing.hpp.

#include "platform_tls.hpp"

#include <aster/sync/oob_pairing.hpp>

#include <functional>
#include <memory>
#include <string>
#include <string_view>

namespace aster::sync::platform {

/// OOB 交换结果。只有双方 6 位数字比对通过后，peer 中的 SPKI pin 才可用于信任。
struct OobResult {
    TlsIdentity local;
    TlsIdentity peer;
    std::string code;       ///< 本地显示的 6 位数字码
    std::string peer_code;  ///< 对端发来的 6 位数字码（应与 code 一致）
    std::string nonce;
    OobVerdict verdict{OobVerdict::Malformed};
};

using OobRead = std::function<bool(std::string* frame, std::string* error)>;
using OobWrite = std::function<bool(std::string_view frame, std::string* error)>;

/// 传输无关的 OOB 帧交换：先交换 offer，再校验双方 SPKI 绑定与数字码。
/// 适用于 RFCOMM 字节流与无硬件的内存回路自检。
bool exchange_oob_frames(const OobRead& receive, const OobWrite& send,
                         const TlsIdentity& local, std::string_view nonce,
                         OobResult* out, std::string* error);

/// 16 字节随机源经 SHA-256 派生 32 位十六进制会话 nonce（仅 SYNC 进程）。
std::string make_oob_nonce();

/// 各平台蓝牙 Classic RFCOMM 适配器；尚未实现的平台 fail-closed，不降级。
class IBluetoothOobBackend {
public:
    virtual ~IBluetoothOobBackend() = default;
    virtual std::string backend_name() const noexcept = 0;

    /// 在指定 RFCOMM channel 上等待一次 OOB 交换（bind_address 为 "any" 或 BD_ADDR）。
    virtual bool serve_once(const std::string& bind_address, unsigned channel,
                            ITlsBackend& tls, std::string_view device_id,
                            std::string_view alias, int timeout_ms,
                            OobResult* out, std::string* error) = 0;

    /// 主动连接对端 BD_ADDR 并完成一次 OOB 交换。
    virtual bool connect_once(const std::string& remote_address, unsigned channel,
                              ITlsBackend& tls, std::string_view device_id,
                              std::string_view alias, int timeout_ms,
                              OobResult* out, std::string* error) = 0;
};

std::unique_ptr<IBluetoothOobBackend> make_bluetooth_oob_backend();

} // namespace aster::sync::platform
