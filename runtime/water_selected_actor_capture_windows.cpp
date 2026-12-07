#include "water_selected_actor_capture_windows.hpp"

#include "image_dispatch_slots_windows.hpp"

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <intrin.h>

#include <atomic>
#include <mutex>
#include <type_traits>

namespace pywel {
namespace {

using RetainMethod = std::uint8_t (*)(void*, std::uint32_t, std::uint32_t);
constexpr std::uint32_t sealed = std::uint32_t{1} << 31;
static_assert(water_selected_actor_capture_limit < sealed);

std::uint8_t forward_retain(void* actor, std::uint32_t operation, std::uint32_t mask);

std::array<WindowsImageDispatchEntry, 3> actor_entries(const NativeSelectedActorRetentionRoute& route) noexcept
{
    auto* const original = reinterpret_cast<void*>(route.entry);
    auto* const forward = reinterpret_cast<void*>(forward_retain);
    return {{{route.slots[0], original, forward}, {route.slots[1], original, forward},
             {route.slots[2], original, forward}}};
}

std::size_t copy_current_process_bytes(void*, std::uint64_t address, std::span<std::uint8_t> output) noexcept
{
    SIZE_T copied = 0;
    return ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<const void*>(address),
                             output.data(), output.size(), &copied) ? copied : 0;
}

bool increment_if_open(std::atomic<std::uint32_t>& counter) noexcept
{
    auto value = counter.load(std::memory_order_relaxed);
    while (value < water_selected_actor_capture_limit) {
        if (counter.compare_exchange_strong(value, value + 1, std::memory_order_relaxed)) {
            return true;
        }
    }
    return false;
}

struct Capture {
    Capture(std::uint64_t base, const NativeSelectedActorRetentionRoute& checked,
            WaterSelectedActorObserver target) noexcept
        : image(base), route(checked), observer(target), slots(base, actor_entries(checked)) {}

    void sample(NativeSelectedActorRetainedCall call, bool deliver) noexcept;
    void observe(NativeSelectedActorRetainedCall call) noexcept;

    const std::uint64_t image;
    const NativeSelectedActorRetentionRoute route;
    const WaterSelectedActorObserver observer;
    WindowsImageDispatchSlots slots;
    std::atomic_bool sampling = false;
    std::atomic<std::uint32_t> observer_state{};
    std::atomic<std::uint32_t> checked{};
    std::atomic<std::uint32_t> selected{};
};

static_assert(std::is_trivially_destructible_v<Capture>);
std::optional<Capture> capture;
constinit std::atomic<Capture*> published = nullptr;
std::mutex control;

bool selected_parent(const Capture& state, std::uint64_t return_slot) noexcept
{
    constexpr auto offset = selected_actor_retention_parent_offset;
    std::array<std::uint8_t, sizeof(std::uint64_t)> address{};
    return return_slot <= UINT64_MAX - offset - (address.size() - 1)
        && copy_current_process_bytes(nullptr, return_slot + offset, address) == address.size()
        && native_bytes::value_at<std::uint64_t>(address, 0) == state.image + state.route.selection_return;
}

void Capture::sample(NativeSelectedActorRetainedCall call, bool deliver) noexcept
{
    if ((!deliver && checked.load(std::memory_order_relaxed) >= water_selected_actor_capture_limit)
        || !selected_parent(*this, call.return_slot)) {
        return;
    }
    const auto counted = increment_if_open(checked);
    if (!counted && !deliver) {
        return;
    }
    const auto actor = match_native_selected_actor_retained_call(image, route, call, copy_current_process_bytes, nullptr);
    if (actor) {
        if (counted) {
            increment_if_open(selected);
        }
        if (deliver) {
            observer.deliver(observer.context, *actor);
        }
    }
}

void Capture::observe(NativeSelectedActorRetainedCall call) noexcept
{
    if (!observer.deliver || !increment_if_open(observer_state)) {
        sample(call, false);
        return;
    }
    sample(call, observer.accept(observer.context));
    observer_state.fetch_sub(1, std::memory_order_release);
}

std::uint8_t forward_retain(void* actor, std::uint32_t operation, std::uint32_t mask)
{
    auto& state = *published.load(std::memory_order_acquire);
    const auto native = reinterpret_cast<RetainMethod>(state.route.entry);
    const bool eligible = state.sampling.load(std::memory_order_acquire)
        && reinterpret_cast<std::uintptr_t>(_ReturnAddress()) == state.image + state.route.retain_return
        && operation == 4 && mask == 0x10;
    const auto answer = native(actor, operation, mask);
    if (eligible && answer == 1) {
        state.observe({reinterpret_cast<std::uintptr_t>(_AddressOfReturnAddress()),
                       reinterpret_cast<std::uintptr_t>(actor), operation, mask, answer});
    }
    return answer;
}

}  // namespace

bool install_windows_water_selected_actor_capture(
    std::uint64_t image, const NativeSelectedActorRetentionRoute& route, WaterSelectedActorObserver observer)
{
    const std::lock_guard lock(control);
    if (capture || !image || !route.retain_return || !route.selection_return
        || static_cast<bool>(observer.accept) != static_cast<bool>(observer.deliver)) {
        return false;
    }
    auto& state = capture.emplace(image, route, observer);
    published.store(&state, std::memory_order_release);
    if (!state.slots.install()) {
        return false;
    }
    state.sampling.store(true, std::memory_order_release);
    return true;
}

bool stop_windows_water_selected_actor_capture()
{
    const std::lock_guard lock(control);
    if (!capture) {
        return true;
    }
    capture->sampling.store(false, std::memory_order_release);
    capture->checked.fetch_or(sealed, std::memory_order_relaxed);
    capture->selected.fetch_or(sealed, std::memory_order_relaxed);
    // Cached forwarders can still call the native method. Once sealed, they
    // cannot acquire the observer context, even if they sampled earlier.
    const auto in_flight = capture->observer_state.fetch_or(sealed, std::memory_order_acq_rel);
    return capture->slots.restore() && (in_flight & ~sealed) == 0;
}

std::optional<WaterSelectedActorCaptureCounts> windows_water_selected_actor_counts() noexcept
{
    const auto* state = published.load(std::memory_order_acquire);
    if (!state) {
        return std::nullopt;
    }
    const auto selected = state->selected.load(std::memory_order_relaxed) & ~sealed;
    const auto checked = state->checked.load(std::memory_order_relaxed) & ~sealed;
    return WaterSelectedActorCaptureCounts{checked, selected};
}

}  // namespace pywel
