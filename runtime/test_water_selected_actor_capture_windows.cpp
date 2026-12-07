#include "water_diagnostic_windows.hpp"

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include <atomic>
#include <cstdio>
#include <cstring>
#include <thread>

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

struct DiagnosticFixture {
    static constexpr std::uint64_t stack = 0xa20000;
    static constexpr std::uint64_t actor_slot = 0x430000;

    static std::size_t read(void* context, std::uint64_t at, std::span<std::uint8_t> out) noexcept
    {
        const auto& fixture = *static_cast<DiagnosticFixture*>(context);
        const auto value = at == actor_slot ? fixture.actor
            : at == stack + support_scheduler_frame_bytes ? fixture.phase_return : 0;
        if (!value || out.size() != sizeof(value)) {
            return 0;
        }
        put(out, 0, value);
        return out.size();
    }

    std::uint64_t actor;
    std::uint64_t phase_return;
    WaterSelectedActorObserver binding{};
    bool stop_in_callback = false;
    bool stopped_in_callback = true;

    WaterSelectedActorObserver observer() noexcept
    {
        return {this, [](void* context) noexcept {
            const auto& fixture = *static_cast<DiagnosticFixture*>(context);
            return fixture.binding.accept(fixture.binding.context);
        }, [](void* context, ObservedNativeSelectedActor actor) noexcept {
            auto& fixture = *static_cast<DiagnosticFixture*>(context);
            fixture.binding.deliver(fixture.binding.context, actor);
            if (fixture.stop_in_callback) {
                fixture.stopped_in_callback = stop_windows_water_selected_actor_capture();
            }
        }};
    }
};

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
    std::array<std::uint8_t, 0xa8> actor{};
    DiagnosticFixture fixture{reinterpret_cast<std::uintptr_t>(actor.data()),
                              image + support_scheduler_first_phase_return};
    WindowsWaterDiagnosticBindings binding(image, GetCurrentThreadId(), DiagnosticFixture::read, nullptr, &fixture);
    fixture.binding = binding.selection_observer();
    if (windows_water_selected_actor_counts()
        || !install_windows_water_selected_actor_capture(image, route, fixture.observer())
        || install_windows_water_selected_actor_capture(image, route)) {
        return 1;
    }
    const auto updates = binding.update_target();
    GatewaySnapshot event{};
    event.rip = image + support_scheduled_call;
    event.rsp = DiagnosticFixture::stack;
    event.gpr[12] = 0x440000;
    event.gpr[1] = DiagnosticFixture::actor_slot;
    event.gpr[2] = 0x450000;
    updates.observe(&event, updates.context);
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
        || binding.counts()->selected_in_scheduler != 3
        || native_calls.load(std::memory_order_relaxed) != 7) {
        return 3;
    }
    std::uint8_t foreign_answer = 0;
    std::jthread foreign([&] {
        foreign_answer = fixture_selected_parent(actor.data(), 4, 0x10, route.slots[0], guard_table);
    });
    foreign.join();
    if (foreign_answer != 1 || binding.counts()->selected_in_scheduler != 3
        || windows_water_selected_actor_counts() != WaterSelectedActorCaptureCounts{5, 4}) {
        return 4;
    }
    for (std::uint32_t i = 0; i < water_selected_actor_capture_limit + 16; ++i) {
        if (fixture_other_parent(actor.data(), 4, 0x10, route.slots[0], guard_table) != 1) {
            return 4;
        }
    }
    if (windows_water_selected_actor_counts() != WaterSelectedActorCaptureCounts{5, 4}) {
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
    const auto before_stop = binding.counts();
    fixture.stop_in_callback = true;
    if (windows_water_selected_actor_counts() != saturated
        || fixture_selected_parent(actor.data(), 4, 0x10, route.slots[0], guard_table) != 1
        || fixture.stopped_in_callback || !stop_windows_water_selected_actor_capture()
        || fixture_selected_parent(actor.data(), 4, 0x10, reinterpret_cast<std::uintptr_t>(&cached), guard_table) != 1
        || windows_water_selected_actor_counts() != saturated) {
        return 5;
    }
    event.rip = image + support_scheduled_return;
    updates.observe(&event, updates.context);
    const auto complete = binding.counts();
    if (!before_stop || !complete || complete->selected_in_scheduler != before_stop->selected_in_scheduler + 1
        || complete->scheduled != 1 || complete->completed_calls != 1) {
        return 5;
    }
    for (const auto slot : route.slots) {
        if (load(slot) != native_retain || !read_only(slot)) {
            return 6;
        }
    }
    std::puts("Verified three atomic actor slots and actual x64 return words with the guarded synthetic actor.");
    std::puts("Verified exact native forwarding, wrong-parent and wrong-guard refusal, bounded counts and restoration.");
    std::puts("Verified owner-thread delivery after the count cap and sealed callbacks after drain, without selection relays.");
}
