#pragma once

#include "field_relay_session_windows.hpp"
#include "water_diagnostic_windows.hpp"
#include "water_world_capture_windows.hpp"

namespace pywel {

// One serialized installer owns the dormant binding and retains every
// backend and each relay target until retirement succeeds. The backend must exclude execution
// during source edits and prove path drain before unwind storage is removed.
// A slot session also requires a mapped-image reader and exclusion from
// other writers to the verified World and Scene routes during installation.
class WindowsWaterDiagnosticSession {
public:
    WindowsWaterDiagnosticSession(
        WindowsWaterDiagnosticBindings& binding,
        std::span<const WindowsFieldRelayPlacement> placements, NativeRangeReader read_code, void* code_context,
        FieldGatewayRegistry registry, FieldRedirectBackend sites, FieldRelayPathDrain paths,
        WindowsWaterFactoryGatewayBinding* factory = nullptr,
        std::optional<WindowsWaterFactorySlotBackend> factory_slot = std::nullopt) noexcept;
    WindowsWaterDiagnosticSession(const WindowsWaterDiagnosticSession&) = delete;
    WindowsWaterDiagnosticSession& operator=(const WindowsWaterDiagnosticSession&) = delete;

    bool install() noexcept;
    bool retire() noexcept;
    WindowsFieldRelayState state() const noexcept { return state_; }

private:
    bool prepare_plan() noexcept;
    static bool stage_factory_slot(void*) noexcept;
    std::span<const WindowsFieldRelay> relays() const noexcept;

    WindowsWaterDiagnosticBindings& binding_;
    std::array<WindowsFieldRelayPlacement, water_transport_relay_count> placements_{};
    const std::size_t count_;
    WindowsWaterFactoryGatewayBinding* const factory_;
    const std::optional<WindowsWaterFactorySlotBackend> factory_slot_;
    std::optional<NativeWaterWorldFactoryRoute> factory_route_;
    std::optional<NativeWaterSceneRegistrationRoute> scene_route_;
    const NativeRangeReader read_code_;
    void* const code_context_;
    FieldGatewayRegistrationSet registrations_;
    const FieldRedirectBackend sites_;
    const FieldRelayPathDrain paths_;
    std::array<WindowsFieldRelay, water_transport_relay_count> plan_{};
    std::optional<FieldRedirectTransaction> redirects_;
    WindowsFieldRelayState state_ = WindowsFieldRelayState::staged;
    bool redirects_live_ = false;
    bool factory_slot_started_ = false;
};

}  // namespace pywel
