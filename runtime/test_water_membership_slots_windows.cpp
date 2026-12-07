#include "water_membership_capture_windows.hpp"
#include "image_dispatch_slots_windows.hpp"

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include <atomic>
#include <cstdio>
#include <latch>
#include <thread>

namespace {

using namespace pywel;

constexpr std::size_t page_bytes = 0x1000;
using WaterMembershipMethod = std::uint8_t (*)(void*, std::uint64_t);
using WaterBodyMethod = const void* (*)(void*, std::uint64_t);

using FixtureCaller = std::uint8_t(void*, std::uint64_t, std::uint64_t);

extern "C" {
FixtureCaller fixture_presence_default;
FixtureCaller fixture_presence_alternate;
FixtureCaller fixture_presence_guarded;
std::uintptr_t fixture_active(void*, std::uint64_t, std::uint64_t, std::uint64_t = 0, std::uint64_t = 0);
extern const std::uint8_t fixture_presence_default_return;
extern const std::uint8_t fixture_presence_alternate_return;
extern const std::uint8_t fixture_presence_guarded_return;
extern const std::uint8_t fixture_active_return;
extern const std::uint8_t fixture_body_return;
}

std::uint8_t native_presence(void* receiver, std::uint64_t key)
{
    return static_cast<std::uint8_t>((*static_cast<std::uint64_t*>(receiver) ^ key) & 1);
}

constexpr std::uint64_t blocked_active_key = 6;
std::atomic_bool block_active = false;
std::atomic_bool active_entered = false;

std::uint8_t native_active(void* receiver, std::uint64_t key)
{
    if (key == blocked_active_key && block_active.load()) {
        active_entered.store(true);
        active_entered.notify_one();
        block_active.wait(true);
    }
    return static_cast<std::uint8_t>((*static_cast<std::uint64_t*>(receiver) ^ key) >> 1 & 1);
}

const void* native_body(void* receiver, std::uint64_t)
{
    return receiver;
}

std::uint8_t forward_presence(void* receiver, std::uint64_t key)
{
    return native_presence(receiver, key);
}

std::uint8_t forward_active(void* receiver, std::uint64_t key)
{
    return native_active(receiver, key);
}

std::array<WindowsImageDispatchEntry, 4> membership_entries(const NativeWaterMembershipRoute& route) noexcept
{
    auto* const presence = reinterpret_cast<void*>(route.presence_entry);
    auto* const active = reinterpret_cast<void*>(route.active_entry);
    auto* const presence_forward = reinterpret_cast<void*>(forward_presence);
    auto* const active_forward = reinterpret_cast<void*>(forward_active);
    return {{
        {route.presence_slots[0], presence, presence_forward}, {route.active_slots[0], active, active_forward},
        {route.presence_slots[1], presence, presence_forward}, {route.active_slots[1], active, active_forward}
    }};
}

std::uint8_t foreign_method(void*, std::uint64_t)
{
    return 9;
}

struct Table {
    WaterMembershipMethod presence;
    WaterMembershipMethod active;
    WaterBodyMethod body;
};

struct DispatchTables {
    Table first;
    std::array<std::uint8_t, page_bytes - sizeof(Table)> padding;
    Table second;
};

static_assert(offsetof(DispatchTables, second) == page_bytes);

#pragma section(".pymem", read)
__declspec(allocate(".pymem")) alignas(4096) constinit DispatchTables dispatch{
    {native_presence, native_active, native_body}, {0x5a}, {native_presence, native_active, native_body}
};

WaterMembershipMethod load_method(std::uint64_t address) noexcept
{
    return *reinterpret_cast<const volatile WaterMembershipMethod*>(address);
}

WaterBodyMethod load_body(std::uint64_t address) noexcept
{
    return *reinterpret_cast<const volatile WaterBodyMethod*>(address);
}

bool read_only(std::uint64_t address, std::uint64_t image) noexcept
{
    MEMORY_BASIC_INFORMATION info{};
    return VirtualQuery(reinterpret_cast<const void*>(address), &info, sizeof(info)) == sizeof(info)
        && reinterpret_cast<std::uintptr_t>(info.AllocationBase) == image && info.State == MEM_COMMIT
        && info.Type == MEM_IMAGE && info.Protect == PAGE_READONLY;
}

bool exactly(const NativeWaterMembershipRoute& route, std::uint64_t image, bool attached) noexcept
{
    for (std::size_t index = 0; index < route.presence_slots.size(); ++index) {
        const auto presence = route.presence_slots[index];
        const auto active = route.active_slots[index];
        const auto body = route.body_slots[index];
        if (!read_only(presence, image) || !read_only(active, image) || !read_only(body, image)
            || load_method(presence) != (attached ? forward_presence : native_presence)
            || load_method(active) != (attached ? forward_active : native_active) || load_body(body) != native_body) {
            return false;
        }
    }
    return *reinterpret_cast<const volatile std::uint8_t*>(dispatch.padding.data()) == 0x5a;
}

bool exchange_fixture(std::uint64_t address, WaterMembershipMethod prior, WaterMembershipMethod next) noexcept
{
    auto* const slot = reinterpret_cast<void* volatile*>(address);
    DWORD old = 0;
    if (!VirtualProtect(reinterpret_cast<void*>(address), sizeof(void*), PAGE_READWRITE, &old)) {
        return false;
    }
    const auto previous = InterlockedCompareExchangePointer(
        slot, reinterpret_cast<void*>(next), reinterpret_cast<void*>(prior));
    DWORD writable = 0;
    return VirtualProtect(reinterpret_cast<void*>(address), sizeof(void*), old, &writable)
        && old == PAGE_READONLY && writable == PAGE_READWRITE && previous == reinterpret_cast<void*>(prior);
}

bool verify_concurrent_calls(std::uint64_t image, const NativeWaterMembershipRoute& route)
{
    std::atomic_uint iterations = 0;
    std::atomic_bool bad = false;
    std::latch running{1};
    std::jthread reader([&](std::stop_token stop) {
        std::uint64_t receiver = 0xa12bcf0987654321;
        std::uint64_t key = 1;
        running.count_down();
        while (!stop.stop_requested()) {
            for (std::size_t index = 0; index < route.presence_slots.size(); ++index) {
                const auto presence = load_method(route.presence_slots[index]);
                const auto active = load_method(route.active_slots[index]);
                if ((presence != native_presence && presence != forward_presence)
                    || (active != native_active && active != forward_active)
                    || presence(&receiver, key) != native_presence(&receiver, key)
                    || active(&receiver, key) != native_active(&receiver, key)) {
                    bad.store(true, std::memory_order_relaxed);
                    return;
                }
            }
            ++key;
            iterations.fetch_add(1, std::memory_order_relaxed);
        }
    });
    running.wait();
    WindowsImageDispatchSlots slots(image, membership_entries(route));
    for (int pass = 0; pass < 24; ++pass) {
        if (!slots.install() || !exactly(route, image, true) || !slots.restore()
            || slots.needs_restore() || !exactly(route, image, false)) {
            return false;
        }
    }
    reader.request_stop();
    reader.join();
    return iterations.load(std::memory_order_relaxed) != 0 && !bad.load(std::memory_order_relaxed);
}

bool verify_qualified_counts(std::uint64_t image, NativeWaterMembershipRoute route)
{
    const auto return_rva = [image](const void* address) {
        return static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(address) - image);
    };
    route.presence_returns = {return_rva(&fixture_presence_default_return),
        return_rva(&fixture_presence_alternate_return), return_rva(&fixture_presence_guarded_return)};
    route.active_return = return_rva(&fixture_active_return);
    route.body_return = return_rva(&fixture_body_return);

    if (windows_water_membership_counts() || !stop_windows_water_membership_capture()
        || !install_windows_water_membership_capture(image, route)
        || install_windows_water_membership_capture(image, route)) {
        return false;
    }
    for (const auto slot : {route.presence_slots.front(), route.presence_slots.back(),
                            route.active_slots.front(), route.active_slots.back(),
                            route.body_slots.front(), route.body_slots.back()}) {
        if (!read_only(slot, image)) {
            return false;
        }
    }

    std::uint64_t receiver = 7;
    const auto cached = load_method(route.presence_slots[0]);
    if (cached(&receiver, 4) != 1
        || fixture_presence_default(&receiver, 4, route.presence_slots[0]) != 1
        || fixture_presence_default(&receiver, 5, route.presence_slots[1]) != 0
        || fixture_presence_alternate(&receiver, 4, route.presence_slots[1]) != 1
        || fixture_presence_guarded(&receiver, 5, route.presence_slots[0]) != 0
        || fixture_presence_guarded(&receiver, 4, route.active_slots[0]) != 1
        || fixture_active(&receiver, 4, route.active_slots[1]) != 1
        || fixture_active(&receiver, 5, route.active_slots[0]) != 1
        || fixture_active(&receiver, 6, route.active_slots[0]) != 0) {
        return false;
    }
    constexpr WaterMembershipCaptureCounts expected{
        {WaterMembershipInvocationCounts{1, 1}, {0, 1}, {1, 0}}, {1, 2}
    };
    if (windows_water_membership_counts() != expected) {
        return false;
    }

    const auto cached_body = load_body(route.body_slots[0]);
    const auto receiver_address = reinterpret_cast<std::uintptr_t>(&receiver);
    if (cached_body == native_body || cached_body(&receiver, 4) != &receiver
        || fixture_active(&receiver, 4, route.active_slots[0], route.body_slots[0], 1) != receiver_address
        || fixture_active(&receiver, 6, route.active_slots[1], route.body_slots[1]) != 0
        || windows_water_membership_counts()->shape_body_pairs != 0
        || fixture_active(&receiver, 4, route.active_slots[0], route.body_slots[0]) != receiver_address
        || windows_water_membership_counts()->shape_body_pairs != 1) {
        return false;
    }
    for (std::uint32_t n = 0; n < water_membership_count_limit + 16; ++n) {
        if (fixture_active(&receiver, 4, route.active_slots[1], route.body_slots[1]) != receiver_address) {
            return false;
        }
    }
    auto bounded = expected;
    ++bounded.active.negative;
    bounded.active.positive = water_membership_count_limit;
    bounded.shape_body_pairs = water_membership_count_limit;
    if (windows_water_membership_counts() != bounded) {
        return false;
    }
    block_active.store(true);
    std::uint8_t answer = 0xff;
    std::jthread in_flight([&] {
        answer = static_cast<std::uint8_t>(fixture_active(&receiver, blocked_active_key, route.active_slots[1]));
    });
    active_entered.wait(false);
    const auto restored = stop_windows_water_membership_capture();
    block_active.store(false);
    block_active.notify_one();
    in_flight.join();
    return restored && answer == 0 && stop_windows_water_membership_capture() && exactly(route, image, false)
        && cached(&receiver, 4) == 1 && cached_body(&receiver, 4) == &receiver
        && windows_water_membership_counts() == bounded;
}

}  // namespace

int main()
{
    const auto image = reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr));
    const NativeWaterMembershipRoute route{
        {reinterpret_cast<std::uintptr_t>(&dispatch.first.presence), reinterpret_cast<std::uintptr_t>(&dispatch.second.presence)},
        {reinterpret_cast<std::uintptr_t>(&dispatch.first.active), reinterpret_cast<std::uintptr_t>(&dispatch.second.active)},
        reinterpret_cast<std::uintptr_t>(native_presence), reinterpret_cast<std::uintptr_t>(native_active),
        {}, 0,
        {reinterpret_cast<std::uintptr_t>(&dispatch.first.body), reinterpret_cast<std::uintptr_t>(&dispatch.second.body)},
        reinterpret_cast<std::uintptr_t>(native_body), 0
    };
    if (!exactly(route, image, false) || route.presence_slots[0] % page_bytes) {
        for (const auto address : route.presence_slots) {
            MEMORY_BASIC_INFORMATION info{};
            VirtualQuery(reinterpret_cast<const void*>(address), &info, sizeof(info));
            std::printf("Fixture table %p protection %#lx owner %p expected %p native %d padding %u\\n",
                        reinterpret_cast<const void*>(address), info.Protect, info.AllocationBase,
                        reinterpret_cast<void*>(image), load_method(address) == native_presence,
                        static_cast<unsigned>(*reinterpret_cast<const volatile std::uint8_t*>(dispatch.padding.data())));
        }
        return 1;
    }
    WindowsImageDispatchSlots slots(image, membership_entries(route));
    if (!slots.install() || !slots.needs_restore() || slots.install() || !exactly(route, image, true)) {
        return 2;
    }
    const auto cached = load_method(route.presence_slots[0]);
    if (!slots.restore() || slots.needs_restore() || !slots.restore() || !exactly(route, image, false)) {
        return 3;
    }
    std::uint64_t receiver = 7;
    if (cached != forward_presence || cached(&receiver, 4) != native_presence(&receiver, 4)) {
        return 4;
    }
    const auto replaced = route.active_slots.back();
    if (!exchange_fixture(replaced, native_active, foreign_method) || slots.install()
        || slots.needs_restore() || load_method(replaced) != foreign_method
        || load_method(route.presence_slots.front()) != native_presence
        || !exchange_fixture(replaced, foreign_method, native_active)) {
        return 5;
    }
    if (!slots.install() || !exchange_fixture(replaced, forward_active, foreign_method)
        || slots.restore() || !slots.needs_restore() || load_method(replaced) != foreign_method
        || load_method(route.presence_slots.front()) != native_presence
        || load_method(route.active_slots.front()) != native_active
        || load_method(route.presence_slots.back()) != native_presence
        || !read_only(replaced, image) || !exchange_fixture(replaced, foreign_method, native_active)
        || !slots.restore() || slots.needs_restore() || !exactly(route, image, false)) {
        return 6;
    }
    auto duplicate = route;
    duplicate.active_slots.back() = route.active_slots.front();
    WindowsImageDispatchSlots duplicate_slots(image, membership_entries(duplicate));
    WindowsImageDispatchSlots wrong_image(image + page_bytes, membership_entries(route));
    if (duplicate_slots.install() || wrong_image.install() || !exactly(route, image, false)) {
        return 7;
    }
    if (!verify_concurrent_calls(image, route)) {
        return 8;
    }
    if (!verify_qualified_counts(image, route)) {
        return 9;
    }
    std::puts("Verified atomic membership slot exchange across two read-only image pages.");
    std::puts("Concurrent callers and cached pointers kept forwarding while slots were installed and restored.");
    std::puts("Verified stale-pointer refusal, conflict-preserving rollback, and exact protection restoration.");
    std::puts("Verified exact returns, positive shape/body pairing, token mismatch refusal, and bounded counts.");
}
