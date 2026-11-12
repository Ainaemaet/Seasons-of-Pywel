#pragma once

#include "field_relay_session_windows.hpp"
#include "water_diagnostic_windows.hpp"

namespace pywel {

// One serialized installer owns the dormant binding and retains every
// backend until retirement succeeds. The backend must exclude execution
// during source edits and prove path drain before unwind storage is removed.
class WindowsWaterDiagnosticSession {
public:
    WindowsWaterDiagnosticSession(
        WindowsWaterDiagnosticBindings& binding,
        const std::array<WindowsFieldRelayPlacement, water_diagnostic_relay_count>& placements,
        NativeRangeReader read_code, void* code_context, FieldGatewayRegistry registry,
        FieldRedirectBackend sites, FieldRelayPathDrain paths) noexcept;
    WindowsWaterDiagnosticSession(const WindowsWaterDiagnosticSession&) = delete;
    WindowsWaterDiagnosticSession& operator=(const WindowsWaterDiagnosticSession&) = delete;

    bool install() noexcept;
    bool retire() noexcept;
    WindowsFieldRelayState state() const noexcept { return state_; }

private:
    WindowsWaterDiagnosticBindings& binding_;
    const std::array<WindowsFieldRelayPlacement, water_diagnostic_relay_count> placements_;
    const NativeRangeReader read_code_;
    void* const code_context_;
    FieldGatewayRegistrationSet registrations_;
    const FieldRedirectBackend sites_;
    const FieldRelayPathDrain paths_;
    std::optional<std::array<WindowsFieldRelay, water_diagnostic_relay_count>> plan_;
    std::optional<FieldRedirectTransaction> redirects_;
    WindowsFieldRelayState state_ = WindowsFieldRelayState::staged;
    bool published_ = false;
};

}  // namespace pywel
