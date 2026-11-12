#pragma once

#include "field_relay_session_windows.hpp"
#include "water_diagnostic_windows.hpp"

namespace pywel {

// One serialized installer owns the dormant binding and retains every
// backend and each relay target until retirement succeeds. The backend must exclude execution
// during source edits and prove path drain before unwind storage is removed.
class WindowsWaterDiagnosticSession {
public:
    WindowsWaterDiagnosticSession(
        WindowsWaterDiagnosticBindings& binding,
        std::span<const WindowsFieldRelayPlacement> placements, NativeRangeReader read_code, void* code_context,
        FieldGatewayRegistry registry, FieldRedirectBackend sites, FieldRelayPathDrain paths,
        WindowsWaterFactoryGatewayBinding* factory = nullptr) noexcept;
    WindowsWaterDiagnosticSession(const WindowsWaterDiagnosticSession&) = delete;
    WindowsWaterDiagnosticSession& operator=(const WindowsWaterDiagnosticSession&) = delete;

    bool install() noexcept;
    bool retire() noexcept;
    WindowsFieldRelayState state() const noexcept { return state_; }

private:
    bool prepare_plan() noexcept;
    std::span<const WindowsFieldRelay> relays() const noexcept;

    WindowsWaterDiagnosticBindings& binding_;
    std::array<WindowsFieldRelayPlacement, water_transport_relay_count> placements_{};
    const std::size_t count_;
    WindowsWaterFactoryGatewayBinding* const factory_;
    const NativeRangeReader read_code_;
    void* const code_context_;
    FieldGatewayRegistrationSet registrations_;
    const FieldRedirectBackend sites_;
    const FieldRelayPathDrain paths_;
    std::array<WindowsFieldRelay, water_transport_relay_count> plan_{};
    std::optional<FieldRedirectTransaction> redirects_;
    WindowsFieldRelayState state_ = WindowsFieldRelayState::staged;
    bool published_ = false;
};

}  // namespace pywel
