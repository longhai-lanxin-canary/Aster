// ADR-014: fail-closed Bluetooth OOB adapter for platforms whose RFCOMM backend
// has not landed yet (Windows / macOS). It never substitutes an insecure transport.

#include "bluetooth_oob.hpp"

#include <memory>
#include <string>
#include <string_view>

namespace aster::sync::platform {
namespace {

constexpr const char* kUnavailable =
    "Bluetooth Classic RFCOMM OOB backend is not built for this platform yet "
    "(ADR-014: Windows / macOS adapters pending)";

class UnavailableBluetoothOobBackend final : public IBluetoothOobBackend {
public:
    std::string backend_name() const noexcept override { return "not-built"; }

    bool serve_once(const std::string&, unsigned, ITlsBackend&, std::string_view,
                    std::string_view, int, OobResult*, std::string* error) override {
        if (error != nullptr) *error = kUnavailable;
        return false;
    }

    bool connect_once(const std::string&, unsigned, ITlsBackend&, std::string_view,
                      std::string_view, int, OobResult*, std::string* error) override {
        if (error != nullptr) *error = kUnavailable;
        return false;
    }
};

} // namespace

std::unique_ptr<IBluetoothOobBackend> make_bluetooth_oob_backend() {
    return std::make_unique<UnavailableBluetoothOobBackend>();
}

} // namespace aster::sync::platform
