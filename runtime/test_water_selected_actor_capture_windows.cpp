#include "water_selected_actor_capture_windows.hpp"

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include <atomic>
#include <cstdio>
#include <cstring>

namespace {

using namespace pywel;
using RetainMethod = std::uint8_t (*)(void*, std::uint32_t, std::uint32_t);
using RetainParent = std::uint8_t(void*, std::uint32_t, std::uint32_t, std::uint64_t, std::uint64_t);

extern "C" {
RetainParent fixture_selected_parent;
RetainParent fixture_other_parent;
extern const std::uint8_t fixture_retain_return;
extern const std::uint8_t fixture_selected_return;
}

std::atomic_uint native_calls = 0;

std::uint8_t native_retain(void* actor, std::uint32_t operation, std::uint32_t mask)
{
    native_calls.fetch_add(1, std::memory_order_relaxed);
    return actor && operation == 4 && mask == 0x10;
}

#pragma section(".pyactors", read)
__declspec(allocate(".pyactors")) constinit std::array<RetainMethod, 3> actor_slots{
    native_retain, native_retain, native_retain
};

RetainMethod load(std::uint64_t address) noexcept
{
    return *reinterpret_cast<const volatile RetainMethod*>(address);
}

bool read_only(std::uint64_t address) noexcept
{
    MEMORY_BASIC_INFORMATION info{};
    return VirtualQuery(reinterpret_cast<const void*>(address), &info, sizeof(info)) == sizeof(info)
        && info.Type == MEM_IMAGE && info.Protect == PAGE_READONLY;
}

void put(std::span<std::uint8_t> bytes, std::size_t offset, std::uint64_t value) noexcept
{
    std::memcpy(bytes.data() + offset, &value, sizeof(value));
}

}  // namespace

int main()
{
    const auto image = reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr));
    const auto return_rva = [image](const void* address) {
        return static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(address) - image);
    };
    const NativeSelectedActorRetentionRoute route{
        {reinterpret_cast<std::uintptr_t>(&actor_slots[0]), reinterpret_cast<std::uintptr_t>(&actor_slots[1]),
         reinterpret_cast<std::uintptr_t>(&actor_slots[2])},
        reinterpret_cast<std::uintptr_t>(native_retain), return_rva(&fixture_retain_return),
        return_rva(&fixture_selected_return)
    };
    if (windows_water_selected_actor_counts() || !install_windows_water_selected_actor_capture(image, route)
        || install_windows_water_selected_actor_capture(image, route)) {
        return 1;
    }
    std::array<std::uint8_t, 0xa8> actor{};
    put(actor, 0, image + 0x5914848);
    put(actor, 0xa0, 0x531000);
    actor[0x94] = 1;
    const auto guard_table = image + 0x5900448;

    for (const auto slot : route.slots) {
        if (!read_only(slot) || load(slot) == native_retain
            || fixture_selected_parent(actor.data(), 4, 0x10, slot, guard_table) != 1) {
            return 2;
        }
    }
    const auto cached = load(route.slots[0]);
    if (fixture_other_parent(actor.data(), 4, 0x10, route.slots[0], guard_table) != 1
        || fixture_selected_parent(actor.data(), 4, 0x10, route.slots[1], guard_table + 8) != 1
        || fixture_selected_parent(actor.data(), 4, 0x20, route.slots[2], guard_table) != 0
        || cached(actor.data(), 4, 0x10) != 1
        || windows_water_selected_actor_counts() != WaterSelectedActorCaptureCounts{4, 3}
        || native_calls.load(std::memory_order_relaxed) != 7) {
        return 3;
    }
    for (std::uint32_t i = 0; i < water_selected_actor_capture_limit + 16; ++i) {
        if (fixture_other_parent(actor.data(), 4, 0x10, route.slots[0], guard_table) != 1) {
            return 4;
        }
    }
    if (windows_water_selected_actor_counts() != WaterSelectedActorCaptureCounts{4, 3}) {
        return 4;
    }
    for (std::uint32_t i = 0; i < water_selected_actor_capture_limit + 16; ++i) {
        if (fixture_selected_parent(actor.data(), 4, 0x10, route.slots[0], guard_table) != 1) {
            return 4;
        }
    }
    constexpr WaterSelectedActorCaptureCounts saturated{
        water_selected_actor_capture_limit, water_selected_actor_capture_limit - 1
    };
    if (windows_water_selected_actor_counts() != saturated || !stop_windows_water_selected_actor_capture()
        || !stop_windows_water_selected_actor_capture() || cached(actor.data(), 4, 0x10) != 1
        || windows_water_selected_actor_counts() != saturated) {
        return 5;
    }
    for (const auto slot : route.slots) {
        if (load(slot) != native_retain || !read_only(slot)) {
            return 6;
        }
    }
    std::puts("Verified three atomic actor slots and actual x64 return words with the guarded synthetic actor.");
    std::puts("Verified exact native forwarding, wrong-parent and wrong-guard refusal, bounded counts and restoration.");
}
