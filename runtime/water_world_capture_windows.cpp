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

extern "C" void pywel_scene_registration_entry(void*, void*, std::uint8_t, std::uint8_t);

namespace {

using Initialize = WindowsWaterLifetimeSource::WorldInitializer;
using Destroy = void* (*)(void*, std::uint32_t);
using WorldFactory = WindowsWaterFactoryGatewayBinding::WorldFactory;
using SceneRegistration = WindowsWaterLifetimeSource::SceneRegistration;
constexpr std::uint32_t sealed = std::uint32_t{1} << 31;

std::uint8_t forward_initialize(void* owner, std::uint8_t mode, void** transfer,
                                std::uint64_t argument, void* configuration,
                                std::uint64_t sixth, std::uint64_t seventh);
void* forward_destroy(void* owner, std::uint32_t flags);
__declspec(noinline) std::uint64_t* forward_factory(
    void* receiver, std::uint64_t* output, void* descriptor, std::uint64_t requested_token);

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
struct FactoryCapture {
    FactoryCapture(std::uint64_t image, NativeWaterWorldFactoryRoute route, WindowsWaterFactoryGatewayBinding& binding,
                   std::optional<WindowsWaterSceneSlotSource> scene,
                   const std::array<WindowsImageDispatchEntry, 2>& entries) noexcept
        : original(reinterpret_cast<WorldFactory>(route.original)), caller_return(route.caller_return), observer(binding),
          scene_original(scene ? reinterpret_cast<SceneRegistration>(scene->route.original) : nullptr),
          scene_observer(scene ? scene->observer : nullptr), slots(image, std::span(entries).first(scene ? 2 : 1))
    {}

    const WorldFactory original;
    const std::uint64_t caller_return;
    WindowsWaterFactoryGatewayBinding& observer;
    const SceneRegistration scene_original;
    WindowsWaterLifetimeSource* const scene_observer;
    WindowsImageDispatchSlots slots;
    std::atomic<std::uint32_t> in_flight{sealed};
};

std::optional<FactoryCapture> factory_capture;
constinit std::atomic<FactoryCapture*> published_factory = nullptr;
std::mutex control;

class Borrow {
public:
    explicit Borrow(std::atomic<std::uint32_t>& in_flight) noexcept : in_flight_(in_flight)
    {
        auto count = in_flight_.load(std::memory_order_relaxed);
        while (count < sealed - 1) {
            if (in_flight_.compare_exchange_weak(count, count + 1, std::memory_order_acquire)) {
                held_ = true;
                break;
            }
        }
    }

    ~Borrow()
    {
        if (held_) {
            in_flight_.fetch_sub(1, std::memory_order_release);
        }
    }

    Borrow(const Borrow&) = delete;
    Borrow& operator=(const Borrow&) = delete;
    explicit operator bool() const noexcept { return held_; }

private:
    std::atomic<std::uint32_t>& in_flight_;
    bool held_ = false;
};

std::uint8_t forward_initialize(void* owner, std::uint8_t mode, void** transfer,
                                std::uint64_t argument, void* configuration,
                                std::uint64_t sixth, std::uint64_t seventh)
{
    auto& state = *published.load(std::memory_order_acquire);
    const Borrow borrow(state.in_flight);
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
    const Borrow borrow(state.in_flight);
    if (borrow) {
        state.source.retire_world_owner(owner);
    }
    return state.destroy(owner, flags);
}

std::uint64_t* forward_factory(void* receiver, std::uint64_t* output, void* descriptor, std::uint64_t requested_token)
{
    auto& state = *published_factory.load(std::memory_order_acquire);
    const auto caller = reinterpret_cast<std::uintptr_t>(_ReturnAddress());
    if (caller == state.caller_return) {
        const Borrow borrow(state.in_flight);
        if (borrow) {
            return state.observer.forward_world_factory(state.original, caller,
                reinterpret_cast<std::uintptr_t>(_AddressOfReturnAddress()), receiver, output, descriptor, requested_token);
        }
    }
    return state.original(receiver, output, descriptor, requested_token);
}

std::size_t read_current_image(void*, std::uint64_t address, std::span<std::uint8_t> bytes) noexcept
{
    SIZE_T copied = 0;
    return ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<const void*>(address), bytes.data(), bytes.size(),
                             &copied) ? copied : 0;
}

}  // namespace

// The assembly caller permits C++ unwind through the observer borrow.
void pywel_forward_scene_registration(
    void* scene, void* attachment, std::uint8_t flag0, std::uint8_t flag1, std::uint64_t caller, std::uint64_t mesh)
{
    auto& state = *published_factory.load(std::memory_order_acquire);
    const Borrow borrow(state.in_flight);
    if (borrow) {
        state.scene_observer->forward_scene_registration(state.scene_original, caller, mesh,
                                                          scene, attachment, flag0, flag1);
    } else {
        state.scene_original(scene, attachment, flag0, flag1);
    }
}

WindowsWaterFactorySlotBackend WindowsWaterFactorySlot::backend(WindowsWaterSlotSet slots) noexcept
{
    return {this,
        [](void* context, std::uint64_t image, NativeWaterWorldFactoryRoute route,
           WindowsWaterFactoryGatewayBinding& observer, std::optional<WindowsWaterSceneSlotSource> scene) noexcept {
            return static_cast<WindowsWaterFactorySlot*>(context)->stage(image, route, observer, scene);
        },
        [](void* context) noexcept { return static_cast<WindowsWaterFactorySlot*>(context)->open(); },
        [](void* context) noexcept { return static_cast<WindowsWaterFactorySlot*>(context)->retire(); },
        slots,
    };
}

bool WindowsWaterFactorySlot::stage(
    std::uint64_t image, NativeWaterWorldFactoryRoute route, WindowsWaterFactoryGatewayBinding& observer,
    std::optional<WindowsWaterSceneSlotSource> scene) noexcept
{
    const std::lock_guard lock{control};
    if (factory_capture || !route.slot || !route.original || !route.caller_return || !observer.target().observe
        || (scene && (!scene->route.slot || !scene->route.original || !scene->observer
                      || !scene->observer->target().observe))) {
        return false;
    }
    std::array<WindowsImageDispatchEntry, 2> entries{
        WindowsImageDispatchEntry{route.slot, reinterpret_cast<void*>(route.original),
                                  reinterpret_cast<void*>(forward_factory)},
    };
    if (scene) {
        entries[1] = {scene->route.slot, reinterpret_cast<void*>(scene->route.original),
                      reinterpret_cast<void*>(pywel_scene_registration_entry)};
    }
    auto& state = factory_capture.emplace(image, route, observer, scene, entries);
    owns_ = true;
    published_factory.store(&state, std::memory_order_release);
    staged_ = state.slots.install();
    return staged_;
}

bool WindowsWaterFactorySlot::open() noexcept
{
    const std::lock_guard lock{control};
    if (!staged_) {
        return false;
    }
    staged_ = false;
    factory_capture->in_flight.store(0, std::memory_order_release);
    return true;
}

bool WindowsWaterFactorySlot::retire() noexcept
{
    const std::lock_guard lock{control};
    if (!owns_) {
        return true;
    }
    staged_ = false;
    auto& state = *factory_capture;
    const auto count = state.in_flight.fetch_or(sealed, std::memory_order_acq_rel);
    if (!state.slots.restore() || (count & ~sealed) != 0) {
        return false;
    }
    owns_ = false;
    return true;
}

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
