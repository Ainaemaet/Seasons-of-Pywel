#pragma once

#include "field_relay_windows.hpp"
#include "water_selected_actor_capture_windows.hpp"

#include <atomic>

namespace pywel {

using WaterDiagnosticCopySource = WaterDiagnosticCopies (*)(void*, const WaterUpdateEvent&) noexcept;

struct WindowsWaterFactorySlotPlan {
    std::array<WindowsFieldRelay, water_transport_slot_relay_count> relays;
    NativeWaterWorldFactoryRoute route;
};

// A single owner supplies the borrowed copies and consumes counters on its
// observing thread. A zero thread leaves admission closed until a session
// publishes the plan and a scheduler entry claims the observer.
class WindowsWaterDiagnosticBindings {
public:
    WindowsWaterDiagnosticBindings(std::uint64_t image, std::uint32_t thread, NativeRangeReader read,
                                   WaterDiagnosticCopySource copies, void* context,
                                   WindowsWaterLifetimeSource* lifetime = nullptr,
                                   WaterDiagnosticBodySink on_bound_body = nullptr) noexcept;
    WindowsWaterDiagnosticBindings(const WindowsWaterDiagnosticBindings&) = delete;
    WindowsWaterDiagnosticBindings& operator=(const WindowsWaterDiagnosticBindings&) = delete;

    FieldGatewayTarget update_target() noexcept { return update_.target(); }
    FieldGatewayTarget selection_target() noexcept { return selection_.target(); }
    // Use this observer when selection comes from the native data table.
    // Stop the table capture before releasing this binding.
    WaterSelectedActorObserver selection_observer() noexcept;
    std::optional<WaterDiagnosticCounts> counts() const noexcept;
    // A management thread can request and take a single copied result.
    // Requests coalesce, and the observing thread never waits for a reader.
    bool request_count_snapshot() noexcept;
    std::optional<WaterDiagnosticCounts> take_count_snapshot() noexcept;

    // The placement order is selection, movement/support, presence, active.
    // Plan only. No code, addresses or unwind registrations are published.
    std::optional<std::array<WindowsFieldRelay, water_diagnostic_relay_count>> plan(
        std::span<const WindowsFieldRelayPlacement> placements, NativeRangeReader read_code,
        void* code_context) noexcept;
    // Diagnostic sites, lifecycle sites, then factory sites. Both native
    // sources must belong to this binding's lifetime provider.
    std::optional<std::array<WindowsFieldRelay, water_transport_relay_count>> plan_transport(
        std::span<const WindowsFieldRelayPlacement> placements, WindowsWaterFactoryGatewayBinding& factory,
        NativeRangeReader read_code, void* code_context) noexcept;

    std::optional<WindowsWaterFactorySlotPlan> plan_transport_with_factory_slot(
        std::span<const WindowsFieldRelayPlacement> placements, WindowsWaterFactoryGatewayBinding& factory,
        NativeRangeReader read_code, void* code_context) noexcept;

private:
    friend class WindowsWaterDiagnosticSession;

    bool build_transport(std::span<const WindowsFieldRelayPlacement> placements,
                         WindowsWaterFactoryGatewayBinding& factory, NativeRangeReader read_code,
                         void* code_context, std::span<WindowsFieldRelay> result) noexcept;

    enum class Admission { dormant, staged, open, closed };
    bool claim_session() noexcept;
    void open_session() noexcept;
    void close_session() noexcept;
    void publish_count_snapshot() noexcept;
    static bool admit_update(void*, std::uint32_t, const GatewaySnapshot*) noexcept;
    static bool admit_selection(void*, std::uint32_t, const GatewaySnapshot*) noexcept;
    static std::size_t read_range(void* context, std::uint64_t at, std::span<std::uint8_t> out) noexcept;
    static void deliver_update(void* context, const WaterUpdateEvent& event) noexcept;
    static void deliver_selection(void* context, ObservedNativeSelectedActor actor) noexcept;

    const std::uint64_t image_;
    std::atomic<std::uint32_t> thread_;
    std::atomic<Admission> admission_;
    const NativeRangeReader read_;
    const WaterDiagnosticCopySource copies_;
    void* const context_;
    WindowsWaterLifetimeSource* const lifetime_;
    const WaterDiagnosticBodySink on_bound_body_;
    WaterDiagnostic diagnostic_;
    WindowsWaterUpdateGatewayBinding update_;
    WindowsSelectedActorGatewayBinding selection_;
    std::atomic<bool> snapshot_requested_{false};
    std::atomic_flag snapshot_busy_{};
    std::optional<WaterDiagnosticCounts> snapshot_;
};

}  // namespace pywel
