#pragma once

#include "native_water_source.hpp"

namespace pywel {

class WindowsWaterLifetimeSource;

std::optional<NativeWaterWorldOwnerRoute> inspect_current_windows_water_world_owner_route() noexcept;

// Supply the audited concrete initializer and deleting-destructor slots. The
// source must use typed World observation and remain alive until stop succeeds.
bool install_windows_water_world_capture(
    std::uint64_t image, NativeWaterWorldOwnerRoute route, WindowsWaterLifetimeSource& source) noexcept;

// Close observation and restore both slots. Cached forwarding pointers keep
// calling the native method, even after the source can be destroyed.
bool stop_windows_water_world_capture() noexcept;

}  // namespace pywel
