#pragma once

#include "native_water_source.hpp"

namespace pywel {

inline constexpr std::uint32_t water_removal_request_count_limit = 1024;

struct WaterRemovalRequestObserver {
    void* context = nullptr;
    void (*deliver)(void*, NativeWaterQueuedRemovalRequest) noexcept = nullptr;
};

std::optional<NativeWaterQueuedRemovalRoute> inspect_current_windows_water_removal_route() noexcept;

// Use the route from the pinned image verifier. The observer receives only
// the scoped command's values on the caller thread. A custom reader and its
// context must remain available until stop returns true.
bool install_windows_water_removal_capture(
    std::uint64_t image, NativeWaterQueuedRemovalRoute route, WaterRemovalRequestObserver observer = {},
    NativeRangeReader read = nullptr, void* read_context = nullptr);

bool stop_windows_water_removal_capture();
std::optional<std::uint32_t> windows_water_removal_request_count() noexcept;

}  // namespace pywel
