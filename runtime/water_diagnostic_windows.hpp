#pragma once

#include "field_relay_windows.hpp"

namespace pywel {

using WaterDiagnosticCopySource = WaterDiagnosticCopies (*)(void*, const WaterUpdateEvent&) noexcept;

inline constexpr auto water_diagnostic_relay_count =
    selected_actor_relay_count + water_update_relay_count + water_presence_relay_count + water_active_relay_count;

// A single owner supplies the borrowed copies and consumes counters on its
// observing thread. The gateway plans bind to this stable object's address.
class WindowsWaterDiagnosticBindings {
public:
    WindowsWaterDiagnosticBindings(std::uint64_t image, std::uint32_t thread, NativeRangeReader read,
                                   WaterDiagnosticCopySource copies, void* context) noexcept;
    WindowsWaterDiagnosticBindings(const WindowsWaterDiagnosticBindings&) = delete;
    WindowsWaterDiagnosticBindings& operator=(const WindowsWaterDiagnosticBindings&) = delete;

    FieldGatewayTarget update_target() noexcept { return update_.target(); }
    FieldGatewayTarget selection_target() noexcept { return selection_.target(); }
    std::optional<WaterDiagnosticCounts> counts() const noexcept;

    // The placement order is selection, movement/support, presence, active.
    // Plan only. No code, addresses or unwind registrations are published.
    std::optional<std::array<WindowsFieldRelay, water_diagnostic_relay_count>> plan(
        std::span<const WindowsFieldRelayPlacement> placements, NativeRangeReader read_code,
        void* code_context) noexcept;

private:
    static std::size_t read_range(void* context, std::uint64_t at, std::span<std::uint8_t> out) noexcept;
    static void deliver_update(void* context, const WaterUpdateEvent& event) noexcept;
    static void deliver_selection(void* context, ObservedNativeSelectedActor actor) noexcept;

    const std::uint32_t thread_;
    const NativeRangeReader read_;
    const WaterDiagnosticCopySource copies_;
    void* const context_;
    WaterDiagnostic diagnostic_;
    WindowsWaterUpdateGatewayBinding update_;
    WindowsSelectedActorGatewayBinding selection_;
};

}  // namespace pywel
