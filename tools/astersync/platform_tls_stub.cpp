// ADR-017 fallback backend for builds without a native TLS implementation yet
// (Windows Schannel / macOS Security.framework land separately). It never
// downgrades to plaintext: every operation fails closed with a clear error.

#include "platform_tls.hpp"

#include <memory>
#include <string>
#include <string_view>

namespace aster::sync::platform {
namespace {

constexpr const char* kUnavailable =
    "native TLS backend is not built for this platform yet (ADR-017: Windows Schannel / "
    "macOS Security.framework pending)";

class UnavailableTlsBackend final : public ITlsBackend {
public:
    std::string backend_name() const noexcept override { return "not-built"; }
    std::string keystore_name() const noexcept override { return "none"; }

    bool ensure_identity(std::string_view, std::string_view, TlsIdentity*, std::string* error)
        override {
        if (error != nullptr) *error = kUnavailable;
        return false;
    }

    std::unique_ptr<ITlsChannel> client_handshake(const lan::Socket&, const TlsPeerPolicy&,
                                                  TlsIdentity* peer, std::string* error) override {
        if (peer != nullptr) *peer = TlsIdentity{};
        if (error != nullptr) *error = kUnavailable;
        return nullptr;
    }

    std::unique_ptr<ITlsChannel> server_handshake(const lan::Socket&, const TlsPeerPolicy&,
                                                  TlsIdentity* peer, std::string* error) override {
        if (peer != nullptr) *peer = TlsIdentity{};
        if (error != nullptr) *error = kUnavailable;
        return nullptr;
    }
};

} // namespace

std::unique_ptr<ITlsBackend> make_tls_backend(std::string keystore_dir) {
    (void)keystore_dir;
    return std::make_unique<UnavailableTlsBackend>();
}

} // namespace aster::sync::platform
