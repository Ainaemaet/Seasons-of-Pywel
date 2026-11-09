#pragma once

#include "field_gateway_windows.hpp"
#include "field_relay.hpp"
#include "season_world.hpp"

namespace pywel {

struct WindowsFieldRelayPlacement {
    std::uint32_t site_rva;
    std::uint64_t gateway;
    std::uint32_t capacity;
};

struct WindowsFieldRelay {
    FieldRelayCode code;
    std::uint64_t gateway;
    GeneratedFieldGateway image;
};

class WindowsFieldRelayPlan {
public:
    std::span<const WindowsFieldRelay, field_relay_count> relays() const noexcept { return relays_; }

private:
    friend std::optional<WindowsFieldRelayPlan> plan_windows_field_relays(
        std::uint64_t, std::span<const WindowsFieldRelayPlacement>, std::uint64_t,
        NativeRangeReader, void*) noexcept;

    WindowsFieldRelayPlan() = default;
    std::array<WindowsFieldRelay, field_relay_count> relays_{};
};

// Builds the complete byte plan before any gateway or redirect is published.
std::optional<WindowsFieldRelayPlan> plan_windows_field_relays(
    std::uint64_t image_base, std::span<const WindowsFieldRelayPlacement> placements,
    std::uint64_t callback, NativeRangeReader read, void* context) noexcept;

struct FieldGatewayRegistry {
    void* context;
    // Seal the gateway and register all of its unwind ranges. A false
    // result leaves no registration for this slot. No site redirect is written.
    bool (*add)(void*, std::size_t, const WindowsFieldRelay&) noexcept;
    // A false result retains this registration and the associated storage.
    bool (*remove)(void*, std::size_t) noexcept;
};

// One owner serializes preparation and retirement. Keep the registry and
// callback object alive until retire() succeeds. The caller separately
// establishes that redirects cannot be entered and old paths are drained.
class FieldGatewayRegistrations {
public:
    FieldGatewayRegistrations(FieldObserverCallbacks& callbacks, FieldGatewayRegistry registry) noexcept
        : callbacks_(callbacks), registry_(registry) {}
    FieldGatewayRegistrations(const FieldGatewayRegistrations&) = delete;
    FieldGatewayRegistrations& operator=(const FieldGatewayRegistrations&) = delete;

    // Unwind readiness alone does not authorize publishing redirects.
    bool prepare(const WindowsFieldRelayPlan& plan) noexcept;
    bool unwind_ready() const noexcept { return !closing_ && registered_ == field_relay_count; }
    bool retire(bool relay_paths_drained) noexcept;

private:
    FieldObserverCallbacks& callbacks_;
    FieldGatewayRegistry registry_;
    std::size_t registered_ = 0;
    bool closing_ = false;
};

}  // namespace pywel
