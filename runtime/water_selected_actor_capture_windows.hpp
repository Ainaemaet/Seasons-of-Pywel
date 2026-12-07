#pragma once

#include "native_water_source.hpp"

namespace pywel {

struct WaterSelectedActorCaptureCounts {
    std::uint32_t checked;
    std::uint32_t selected;

    bool operator==(const WaterSelectedActorCaptureCounts&) const = default;
};

inline constexpr std::uint32_t water_selected_actor_capture_limit = 1024;

struct WaterSelectedActorObserver {
    void* context = nullptr;
    bool (*accept)(void*) noexcept = nullptr;
    void (*deliver)(void*, ObservedNativeSelectedActor) noexcept = nullptr;
};

// Use the exact route from the image verifier. The capture retains no actor,
// user pointer or native guard and can be installed once per process. An
// optional observer borrows the verified actor synchronously on its owner
// thread. Keep its context alive until stop returns true.
bool install_windows_water_selected_actor_capture(
    std::uint64_t image, const NativeSelectedActorRetentionRoute& route, WaterSelectedActorObserver observer = {});
// The private probe checks the disk and mapped field profiles before this
// exact retained-actor route check.
std::optional<NativeSelectedActorRetentionRoute> inspect_current_water_selected_actor_route();

bool stop_windows_water_selected_actor_capture();
std::optional<WaterSelectedActorCaptureCounts> windows_water_selected_actor_counts() noexcept;

}  // namespace pywel
