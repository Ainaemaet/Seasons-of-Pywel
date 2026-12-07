#include "water_removal_capture_windows.hpp"

#include "image_dispatch_slots_windows.hpp"

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <intrin.h>

#include <atomic>
#include <mutex>
#include <type_traits>

extern "C" {
void pywel_water_removal_slot();
constinit std::uint64_t pywel_water_removal_original = 0;
}

namespace pywel {
namespace {

constexpr std::uint32_t sealed = std::uint32_t{1} << 31;
static_assert(water_removal_request_count_limit < sealed);

bool increment_below(std::atomic<std::uint32_t>& value, std::uint32_t limit) noexcept
{
    auto previous = value.load(std::memory_order_relaxed);
    while (previous < limit) {
        if (value.compare_exchange_strong(previous, previous + 1, std::memory_order_acquire)) {
            return true;
        }
    }
    return false;
}

std::size_t copy_current_process_bytes(void*, std::uint64_t address, std::span<std::uint8_t> bytes) noexcept
{
    SIZE_T copied = 0;
    return ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<const void*>(address), bytes.data(), bytes.size(),
                             &copied) ? copied : 0;
}

std::array<WindowsImageDispatchEntry, 1> removal_entries(NativeWaterQueuedRemovalRoute route) noexcept
{
    return {{{route.slot, reinterpret_cast<void*>(route.original), reinterpret_cast<void*>(pywel_water_removal_slot)}}};
}

struct Capture {
    Capture(std::uint64_t base, NativeWaterQueuedRemovalRoute route, WaterRemovalRequestObserver target,
            NativeRangeReader reader, void* reader_context) noexcept
        : image(base), observer(target), read(reader), read_context(reader_context),
          slots(base, removal_entries(route)) {}

    const std::uint64_t image;
    const WaterRemovalRequestObserver observer;
    const NativeRangeReader read;
    void* const read_context;
    WindowsImageDispatchSlots slots;
    std::atomic<std::uint32_t> in_flight{sealed};
    std::atomic<std::uint32_t> count{};
};

static_assert(std::is_trivially_destructible_v<Capture>);
std::optional<Capture> capture;
constinit std::atomic<Capture*> published = nullptr;
std::mutex control;

}  // namespace

extern "C" void pywel_observe_water_removal(
    void* receiver, const std::uint64_t* tokens, std::int32_t count, std::uint32_t lane,
    std::uint64_t return_slot) noexcept
{
    auto& state = *published.load(std::memory_order_acquire);
    if ((!state.observer.deliver && state.count.load(std::memory_order_relaxed) >= water_removal_request_count_limit)
        || !increment_below(state.in_flight, sealed - 1)) {
        return;
    }

    const auto request = read_native_water_queued_removal_request(state.image, {receiver, tokens, count, lane},
                                                                 {return_slot, __readgsqword(0x58)},
                                                                 state.read, state.read_context);
    if (request) {
        increment_below(state.count, water_removal_request_count_limit);
        if (state.observer.deliver) {
            state.observer.deliver(state.observer.context, *request);
        }
    }
    state.in_flight.fetch_sub(1, std::memory_order_release);
}

std::optional<NativeWaterQueuedRemovalRoute> inspect_current_windows_water_removal_route() noexcept
{
    const auto image = reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr));
    return inspect_native_water_queued_removal_route(image, copy_current_process_bytes, nullptr);
}

bool install_windows_water_removal_capture(
    std::uint64_t image, NativeWaterQueuedRemovalRoute route, WaterRemovalRequestObserver observer,
    NativeRangeReader read, void* read_context)
{
    const std::lock_guard lock(control);
    if (capture || !image || !route.slot || !route.original
        || (!read && inspect_current_windows_water_removal_route() != route)) {
        return false;
    }

    auto& state = capture.emplace(image, route, observer, read ? read : copy_current_process_bytes, read_context);
    pywel_water_removal_original = route.original;
    published.store(&state, std::memory_order_release);
    if (!state.slots.install()) {
        return false;
    }
    state.in_flight.store(0, std::memory_order_release);
    return true;
}

bool stop_windows_water_removal_capture()
{
    const std::lock_guard lock(control);
    if (!capture) {
        return true;
    }
    const auto in_flight = capture->in_flight.fetch_or(sealed, std::memory_order_acq_rel);
    // The callback and original stay published for cached native callers.
    return capture->slots.restore() && (in_flight & ~sealed) == 0;
}

std::optional<std::uint32_t> windows_water_removal_request_count() noexcept
{
    const auto* state = published.load(std::memory_order_acquire);
    return state ? std::optional{state->count.load(std::memory_order_relaxed)} : std::nullopt;
}

}  // namespace pywel
