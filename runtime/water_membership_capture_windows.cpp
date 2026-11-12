#include "water_membership_capture_windows.hpp"

#include "image_dispatch_slots_windows.hpp"

#include <intrin.h>

#include <algorithm>
#include <atomic>
#include <limits>
#include <mutex>
#include <type_traits>

namespace pywel {
namespace {

template<bool active>
std::uint8_t forward_membership(void* receiver, std::uint64_t token);

struct InvocationCounts {
    static constexpr std::uint32_t sealed = std::uint32_t{1} << 31;
    static_assert(water_membership_count_limit < sealed);

    void record(std::uint8_t answer) noexcept
    {
        auto& count = answers[answer];
        auto previous = count.load(std::memory_order_relaxed);
        while (previous < water_membership_count_limit
               && !count.compare_exchange_strong(previous, previous + 1, std::memory_order_relaxed)) {
        }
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

std::array<WindowsImageDispatchEntry, 4> membership_entries(const NativeWaterMembershipRoute& route) noexcept
{
    auto* const presence = reinterpret_cast<void*>(route.presence_entry);
    auto* const active = reinterpret_cast<void*>(route.active_entry);
    auto* const presence_forward = reinterpret_cast<void*>(forward_membership<false>);
    auto* const active_forward = reinterpret_cast<void*>(forward_membership<true>);
    return {{
        {route.presence_slots[0], presence, presence_forward}, {route.active_slots[0], active, active_forward},
        {route.presence_slots[1], presence, presence_forward}, {route.active_slots[1], active, active_forward}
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
};

static_assert(std::is_trivially_destructible_v<Capture>);
std::optional<Capture> capture;
constinit std::atomic<Capture*> published = nullptr;
std::mutex control;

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
    return answer;
}

}  // namespace

bool install_windows_water_membership_capture(std::uint64_t image, const NativeWaterMembershipRoute& route)
{
    const std::lock_guard lock(control);
    if (capture) {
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
    return counts;
}

}  // namespace pywel
