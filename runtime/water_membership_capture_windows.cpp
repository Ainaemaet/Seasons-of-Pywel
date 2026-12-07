#include "water_membership_capture_windows.hpp"

#include "image_dispatch_slots_windows.hpp"

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <intrin.h>

#include <algorithm>
#include <atomic>
#include <limits>
#include <mutex>
#include <type_traits>
#include <utility>

namespace pywel {
namespace {

template<bool active>
std::uint8_t forward_membership(void* receiver, std::uint64_t token);

const void* forward_shape_body(void* receiver, std::uint64_t token);

constexpr std::uint32_t sealed = std::uint32_t{1} << 31;
static_assert(water_membership_count_limit < sealed);

void record_count(std::atomic<std::uint32_t>& count) noexcept
{
    auto previous = count.load(std::memory_order_relaxed);
    while (previous < water_membership_count_limit
           && !count.compare_exchange_strong(previous, previous + 1, std::memory_order_relaxed)) {
    }
}

struct InvocationCounts {
    void record(std::uint8_t answer) noexcept
    {
        record_count(answers[answer]);
    }

    void stop() noexcept
    {
        for (auto& answer : answers) {
            answer.fetch_or(sealed, std::memory_order_relaxed);
        }
    }

    WaterMembershipInvocationCounts copy() const noexcept
    {
        return {answers[0].load(std::memory_order_relaxed) & ~sealed,
                answers[1].load(std::memory_order_relaxed) & ~sealed};
    }

    std::array<std::atomic<std::uint32_t>, 2> answers{};
};

using WaterMembershipMethod = std::uint8_t (*)(void*, std::uint64_t);
using WaterBodyMethod = const void* (*)(void*, std::uint64_t);

struct ShapeCall {
    std::uintptr_t receiver;
    std::uint64_t token;
    std::uintptr_t return_slot;

    bool operator==(const ShapeCall&) const = default;
};

// The pinned positive branch calls the getter next from the same frame.
// These values are used only for equality and never dereferenced here.
constinit thread_local ShapeCall active_shape_call{};

std::array<WindowsImageDispatchEntry, 6> membership_entries(const NativeWaterMembershipRoute& route) noexcept
{
    auto* const presence = reinterpret_cast<void*>(route.presence_entry);
    auto* const active = reinterpret_cast<void*>(route.active_entry);
    auto* const presence_forward = reinterpret_cast<void*>(forward_membership<false>);
    auto* const active_forward = reinterpret_cast<void*>(forward_membership<true>);
    auto* const body = reinterpret_cast<void*>(route.body_entry);
    auto* const body_forward = reinterpret_cast<void*>(forward_shape_body);
    return {{
        {route.presence_slots[0], presence, presence_forward}, {route.active_slots[0], active, active_forward},
        {route.body_slots[0], body, body_forward},
        {route.presence_slots[1], presence, presence_forward}, {route.active_slots[1], active, active_forward},
        {route.body_slots[1], body, body_forward}
    }};
}

struct Capture {
    Capture(std::uint64_t base, const NativeWaterMembershipRoute& checked) noexcept
        : image(base), route(checked), slots(base, membership_entries(checked))
    {
    }

    template<bool active>
    void record(std::uintptr_t address, std::uint8_t answer) noexcept
    {
        if (answer > 1 || address < image || address - image > std::numeric_limits<std::uint32_t>::max()
            || !sampling.load(std::memory_order_acquire)) {
            return;
        }
        const auto rva = static_cast<std::uint32_t>(address - image);
        if constexpr (active) {
            if (rva == route.active_return) {
                active_counts.record(answer);
            }
        } else {
            const auto match = std::ranges::find(route.presence_returns, rva);
            if (match != route.presence_returns.end()) {
                presence_counts[static_cast<std::size_t>(match - route.presence_returns.begin())].record(answer);
            }
        }
    }

    const std::uint64_t image;
    const NativeWaterMembershipRoute route;
    WindowsImageDispatchSlots slots;
    std::atomic_bool sampling = false;
    std::array<InvocationCounts, 3> presence_counts;
    InvocationCounts active_counts;
    std::atomic<std::uint32_t> shape_body_pairs{};
    std::atomic<std::uint32_t> guarded_default_shared{};
};

static_assert(std::is_trivially_destructible_v<Capture>);
std::optional<Capture> capture;
constinit std::atomic<Capture*> published = nullptr;
std::mutex control;

std::size_t copy_current_process_bytes(void*, std::uint64_t address, std::span<std::uint8_t> bytes) noexcept
{
    SIZE_T copied = 0;
    return ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<const void*>(address), bytes.data(), bytes.size(),
                             &copied) ? copied : 0;
}

template<bool active>
std::uint8_t forward_membership(void* receiver, std::uint64_t token)
{
    const auto caller = reinterpret_cast<std::uintptr_t>(_ReturnAddress());
    auto& state = *published.load(std::memory_order_acquire);
    const auto method = reinterpret_cast<WaterMembershipMethod>(
        active ? state.route.active_entry : state.route.presence_entry);
    const auto sampling = state.sampling.load(std::memory_order_acquire);
    const auto answer = method(receiver, token);
    if (sampling) {
        state.record<active>(caller, answer);
    }
    if constexpr (active) {
        active_shape_call = {};
        if (sampling && answer == 1 && caller == state.image + state.route.active_return
            && state.shape_body_pairs.load(std::memory_order_relaxed) < water_membership_count_limit) {
            active_shape_call = ShapeCall{reinterpret_cast<std::uintptr_t>(receiver), token,
                                          reinterpret_cast<std::uintptr_t>(_AddressOfReturnAddress())};
        }
    } else if (sampling && answer == 1 && caller == state.image + state.route.presence_returns.back()
               && state.guarded_default_shared.load(std::memory_order_relaxed) < water_membership_count_limit) {
        const NativeWaterGuardedPresenceCall call{
            reinterpret_cast<std::uintptr_t>(_AddressOfReturnAddress()), __readgsqword(0x58),
            reinterpret_cast<std::uintptr_t>(receiver)
        };
        if (matches_native_water_guarded_presence(state.image, call, copy_current_process_bytes, nullptr)) {
            record_count(state.guarded_default_shared);
        }
    }
    return answer;
}

const void* forward_shape_body(void* receiver, std::uint64_t token)
{
    auto& state = *published.load(std::memory_order_acquire);
    const auto method = reinterpret_cast<WaterBodyMethod>(state.route.body_entry);
    const auto pending = std::exchange(active_shape_call, ShapeCall{});
    const auto body = method(receiver, token);
    if (pending.return_slot && body && state.sampling.load(std::memory_order_acquire)
        && reinterpret_cast<std::uintptr_t>(_ReturnAddress()) == state.image + state.route.body_return
        && pending == ShapeCall{reinterpret_cast<std::uintptr_t>(receiver), token,
                                reinterpret_cast<std::uintptr_t>(_AddressOfReturnAddress())}) {
        record_count(state.shape_body_pairs);
    }
    return body;
}

}  // namespace

bool install_windows_water_membership_capture(std::uint64_t image, const NativeWaterMembershipRoute& route)
{
    const std::lock_guard lock(control);
    if (capture || !route.active_return || !route.body_return) {
        return false;
    }

    auto& state = capture.emplace(image, route);
    // Publish originals before any slot can call the forwarder. Keep them
    // available even after rollback because callers can cache method pointers.
    published.store(&state, std::memory_order_release);
    if (!state.slots.install()) {
        return false;
    }
    state.sampling.store(true, std::memory_order_release);
    return true;
}

bool stop_windows_water_membership_capture()
{
    const std::lock_guard lock(control);
    if (!capture) {
        return true;
    }
    capture->sampling.store(false, std::memory_order_release);
    for (auto& counts : capture->presence_counts) {
        counts.stop();
    }
    capture->active_counts.stop();
    capture->shape_body_pairs.fetch_or(sealed, std::memory_order_relaxed);
    capture->guarded_default_shared.fetch_or(sealed, std::memory_order_relaxed);
    return capture->slots.restore();
}

std::optional<WaterMembershipCaptureCounts> windows_water_membership_counts() noexcept
{
    const auto* state = published.load(std::memory_order_acquire);
    if (!state) {
        return std::nullopt;
    }
    WaterMembershipCaptureCounts counts{};
    for (std::size_t index = 0; index < counts.presence.size(); ++index) {
        counts.presence[index] = state->presence_counts[index].copy();
    }
    counts.active = state->active_counts.copy();
    counts.shape_body_pairs = state->shape_body_pairs.load(std::memory_order_relaxed) & ~sealed;
    counts.guarded_default_shared = state->guarded_default_shared.load(std::memory_order_relaxed) & ~sealed;
    return counts;
}

}  // namespace pywel
