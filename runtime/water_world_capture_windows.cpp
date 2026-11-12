#include "water_world_capture_windows.hpp"

#include "field_relay_windows.hpp"
#include "image_dispatch_slots_windows.hpp"

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <intrin.h>

#include <atomic>
#include <mutex>

namespace pywel {
namespace {

using Initialize = WindowsWaterLifetimeSource::WorldInitializer;
using Destroy = void* (*)(void*, std::uint32_t);
constexpr std::uint32_t sealed = std::uint32_t{1} << 31;

std::uint8_t forward_initialize(void* owner, std::uint8_t mode, void** transfer,
                                std::uint64_t argument, void* configuration,
                                std::uint64_t sixth, std::uint64_t seventh);
void* forward_destroy(void* owner, std::uint32_t flags);

std::array<WindowsImageDispatchEntry, 2> owner_entries(NativeWaterWorldOwnerRoute route) noexcept
{
    return {{{route.initialize.slot, reinterpret_cast<void*>(route.initialize.original),
              reinterpret_cast<void*>(forward_initialize)},
             {route.destroy_slot, reinterpret_cast<void*>(route.destroy_original),
              reinterpret_cast<void*>(forward_destroy)}}};
}

struct Capture {
    Capture(std::uint64_t image, NativeWaterWorldOwnerRoute route, WindowsWaterLifetimeSource& observer) noexcept
        : initialize(reinterpret_cast<Initialize>(route.initialize.original)),
          destroy(reinterpret_cast<Destroy>(route.destroy_original)), initialize_return(route.initialize_return),
          source(observer), slots(image, owner_entries(route))
    {}

    const Initialize initialize;
    const Destroy destroy;
    const std::uint64_t initialize_return;
    WindowsWaterLifetimeSource& source;
    WindowsImageDispatchSlots slots;
    std::atomic<std::uint32_t> in_flight{sealed};
    bool observing = false;
};

std::optional<Capture> capture;
constinit std::atomic<Capture*> published = nullptr;
std::mutex control;

class Borrow {
public:
    explicit Borrow(Capture& state) noexcept : state_(state)
    {
        auto count = state_.in_flight.load(std::memory_order_relaxed);
        while (count < sealed - 1) {
            if (state_.in_flight.compare_exchange_weak(count, count + 1, std::memory_order_acquire)) {
                held_ = true;
                break;
            }
        }
    }

    ~Borrow()
    {
        if (held_) {
            state_.in_flight.fetch_sub(1, std::memory_order_release);
        }
    }

    Borrow(const Borrow&) = delete;
    Borrow& operator=(const Borrow&) = delete;
    explicit operator bool() const noexcept { return held_; }

private:
    Capture& state_;
    bool held_ = false;
};

std::uint8_t forward_initialize(void* owner, std::uint8_t mode, void** transfer,
                                std::uint64_t argument, void* configuration,
                                std::uint64_t sixth, std::uint64_t seventh)
{
    auto& state = *published.load(std::memory_order_acquire);
    const Borrow borrow(state);
    if (borrow) {
        if (reinterpret_cast<std::uintptr_t>(_ReturnAddress()) == state.initialize_return) {
            return state.source.forward_world_initializer(
                state.initialize, owner, mode, transfer, argument, configuration, sixth, seventh);
        }
        state.source.retire_world_owner(owner);
    }
    return state.initialize(owner, mode, transfer, argument, configuration, sixth, seventh);
}

void* forward_destroy(void* owner, std::uint32_t flags)
{
    auto& state = *published.load(std::memory_order_acquire);
    const Borrow borrow(state);
    if (borrow) {
        state.source.retire_world_owner(owner);
    }
    return state.destroy(owner, flags);
}

std::size_t read_current_image(void*, std::uint64_t address, std::span<std::uint8_t> bytes) noexcept
{
    SIZE_T copied = 0;
    return ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<const void*>(address), bytes.data(), bytes.size(),
                             &copied) ? copied : 0;
}

}  // namespace

std::optional<NativeWaterWorldOwnerRoute> inspect_current_windows_water_world_owner_route() noexcept
{
    const auto image = reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr));
    return inspect_native_water_world_owner_route(image, read_current_image, nullptr);
}

bool install_windows_water_world_capture(
    std::uint64_t image, NativeWaterWorldOwnerRoute route, WindowsWaterLifetimeSource& source) noexcept
{
    const std::lock_guard lock{control};
    if (capture || !source.accepts_world_slots(image) || !route.initialize.slot || !route.initialize.original
        || !route.destroy_slot || !route.destroy_original || !route.initialize_return) {
        return false;
    }

    auto& state = capture.emplace(image, route, source);
    published.store(&state, std::memory_order_release);
    if (!state.slots.install()) {
        return false;
    }
    state.observing = true;
    state.in_flight.store(0, std::memory_order_release);
    return true;
}

bool stop_windows_water_world_capture() noexcept
{
    const std::lock_guard lock{control};
    if (!capture) {
        return true;
    }
    auto& state = *capture;
    const auto count = state.in_flight.fetch_or(sealed, std::memory_order_acq_rel);
    if (state.observing) {
        state.source.close_world_slots();
        state.observing = false;
    }
    return state.slots.restore() && (count & ~sealed) == 0;
}

}  // namespace pywel
