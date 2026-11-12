#pragma once

#include "native_water_source.hpp"

namespace pywel {

class WindowsWaterLifetimeSource;
class WindowsWaterFactoryGatewayBinding;

struct WindowsWaterFactorySlotBackend {
    void* context;
    // Stage native forwarding with observation sealed. Even failed staging
    // may require retirement. A false retirement retains the backend.
    bool (*stage)(void*, std::uint64_t, NativeWaterWorldFactoryRoute, WindowsWaterFactoryGatewayBinding&) noexcept;
    bool (*open)(void*) noexcept;
    bool (*retire)(void*) noexcept;
};

// One observation session per process. The original method and sealed
// forwarding state survive retirement for already loaded method pointers.
class WindowsWaterFactorySlot {
public:
    WindowsWaterFactorySlot() = default;
    WindowsWaterFactorySlot(const WindowsWaterFactorySlot&) = delete;
    WindowsWaterFactorySlot& operator=(const WindowsWaterFactorySlot&) = delete;

    WindowsWaterFactorySlotBackend backend() noexcept;

private:
    bool stage(std::uint64_t image, NativeWaterWorldFactoryRoute route,
               WindowsWaterFactoryGatewayBinding& observer) noexcept;
    bool open() noexcept;
    bool retire() noexcept;

    bool owns_ = false;
    bool staged_ = false;
};

std::optional<NativeWaterWorldOwnerRoute> inspect_current_windows_water_world_owner_route() noexcept;

// Supply the audited concrete initializer and deleting-destructor slots. The
// source must use typed World observation and remain alive until stop succeeds.
bool install_windows_water_world_capture(
    std::uint64_t image, NativeWaterWorldOwnerRoute route, WindowsWaterLifetimeSource& source) noexcept;

// Close observation and restore both slots. Cached forwarding pointers keep
// calling the native method, even after the source can be destroyed.
bool stop_windows_water_world_capture() noexcept;

}  // namespace pywel
