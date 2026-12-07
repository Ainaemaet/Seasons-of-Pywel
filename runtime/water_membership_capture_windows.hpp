#pragma once

#include "native_water_source.hpp"

namespace pywel {

struct WaterMembershipInvocationCounts {
    std::uint32_t negative;
    std::uint32_t positive;

    bool operator==(const WaterMembershipInvocationCounts&) const = default;
};

struct WaterMembershipCaptureCounts {
    std::array<WaterMembershipInvocationCounts, 3> presence;
    WaterMembershipInvocationCounts active;
    std::uint32_t shape_body_pairs = 0;
    std::uint32_t guarded_default_shared = 0;

    bool operator==(const WaterMembershipCaptureCounts&) const = default;
};

inline constexpr std::uint32_t water_membership_count_limit = 1024;

// Available in the private probe build. Reads bounded ranges in the current main image.
std::optional<NativeWaterMembershipRoute> inspect_current_water_membership_route();

// The caller qualifies the mapped-image route first. One diagnostic can be
// installed per process. The active and getter callbacks compare temporary
// identities on the same thread. Only counts are exposed.
bool install_windows_water_membership_capture(std::uint64_t image, const NativeWaterMembershipRoute& route);

// Stop sampling and restore the exact original entries. On a conflict the
// remaining forwarders stay callable and restoration can be retried.
bool stop_windows_water_membership_capture();

// Each counter is independent and saturates at water_membership_count_limit.
std::optional<WaterMembershipCaptureCounts> windows_water_membership_counts() noexcept;

}  // namespace pywel
