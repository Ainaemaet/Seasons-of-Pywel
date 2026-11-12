#include "nas_water_donors_windows.hpp"

#include "nas_water_reader_windows.hpp"
#include "nas_water_resources_windows.hpp"
#include "native_nas_water_queue.hpp"

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <intrin.h>
#include <MinHook.h>

#include <atomic>

namespace pywel {
namespace {

using Queue = void (*)(void*);
using Drain = std::uintptr_t (*)(void*);
Queue previous_queue = nullptr;
Drain previous_drain = nullptr;
std::uint64_t image = 0;
water_pami::Api api;
NativeNasWaterDonors donors;
constinit std::atomic<bool> installed{false};
constinit std::atomic_flag attempted{};
constinit std::atomic<bool> foreign_shutdown{false};
thread_local unsigned callback_depth = 0;
thread_local const NativeNasWaterOwner* inside = nullptr;

struct Callback {
    Callback() noexcept { ++callback_depth; }
    ~Callback() { --callback_depth; }
};

struct OwnerScope {
    explicit OwnerScope(const NativeNasWaterOwner& owner) noexcept { inside = &owner; }
    ~OwnerScope()
    {
        inside = nullptr;
        donors.leave();
    }
};

bool copy_bytes(void* destination, std::uintptr_t from, std::size_t bytes) noexcept
{
    constexpr std::uintptr_t end = 0x00007fffffff0000;
    if (!destination || !bytes || bytes > 4096 || from < 0x10000 || from > end - bytes) {
        return false;
    }
    __try {
        std::memcpy(destination, reinterpret_cast<const void*>(from), bytes);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

std::size_t read_bytes(void*, std::uint64_t from, std::span<std::uint8_t> out) noexcept
{
    return copy_bytes(out.data(), from, out.size()) ? out.size() : 0;
}

bool is_main(std::uint32_t thread) noexcept
{
    std::uint32_t main = 0;
    return copy_bytes(&main, image + 0x6ea5c78, sizeof(main)) && main == thread;
}

std::optional<NativeNasWaterLineage> current_lineage(std::uint32_t thread) noexcept
{
    std::uint64_t tls = 0;
    if (!copy_bytes(&tls, __readgsqword(0x58), sizeof(tls))) {
        return std::nullopt;
    }
    return inspect_nas_water_lineage(image, thread, tls, read_bytes, nullptr);
}

bool admit(water_pami::Action action, const water_pami::Phase& phase) noexcept
{
    if (!inside || foreign_shutdown.load(std::memory_order_acquire)) {
        return false;
    }
    const auto thread = GetCurrentThreadId();
    const auto lineage = current_lineage(thread);
    return lineage && donors.admits(action, phase, {inside->manager, thread, *lineage});
}

bool published(const water_pami::Family& family) noexcept
{
    const auto* resources = current_nas_water_resources();
    return resources && resources->contains(family);
}

void queue_entry(void* manager)
{
    const auto caller = reinterpret_cast<std::uintptr_t>(_ReturnAddress());
    const auto error = GetLastError();
    Callback callback;
    const auto thread = GetCurrentThreadId();
    const bool eligible = installed.load(std::memory_order_acquire) && callback_depth == 1
        && caller == image + nas_water_queue_return && is_main(thread)
        && !foreign_shutdown.load(std::memory_order_acquire);
    const auto before = eligible ? current_lineage(thread) : std::nullopt;
    SetLastError(error);
    previous_queue(manager);
    const auto forwarded_error = GetLastError();

    if (before && !foreign_shutdown.load(std::memory_order_acquire)) {
        const auto after = current_lineage(thread);
        const auto* resources = current_nas_water_resources();
        const auto owner = reinterpret_cast<std::uintptr_t>(manager);
        if (after && resources && donors.enter_queue({owner, thread, *before}, {owner, thread, *after})) {
            const NativeNasWaterOwner current{owner, thread, *after};
            const OwnerScope scope(current);
            try {
                donors.prepare(api, *resources->pami_family(0), *resources->pami_family(3));
            } catch (...) {
                // Preserve any explicitly owned partial reference for the native drain.
            }
        }
    }
    SetLastError(forwarded_error);
}

std::uintptr_t drain_entry(void* queue)
{
    const auto caller = reinterpret_cast<std::uintptr_t>(_ReturnAddress());
    const auto error = GetLastError();
    Callback callback;
    const auto thread = GetCurrentThreadId();
    bool entered = false;
    if (installed.load(std::memory_order_acquire) && caller == image + nas_water_drain_return) {
        if (!is_main(thread) || inside) {
            foreign_shutdown.store(true, std::memory_order_release);
        } else {
            const auto lineage = current_lineage(thread);
            if (lineage && lineage->physics_queue == reinterpret_cast<std::uintptr_t>(queue)) {
                entered = donors.enter_drain(thread, *lineage);
                if (entered) {
                    const OwnerScope scope(*donors.draining_owner());
                    donors.release();
                }
            } else {
                donors.close();
            }
        }
    }

    SetLastError(error);
    const auto result = previous_drain(queue);
    const auto forwarded_error = GetLastError();
    if (entered) {
        donors.drain_forwarded();
    }
    SetLastError(forwarded_error);
    return result;
}

struct Entry {
    std::uintptr_t rva;
    std::array<std::uint8_t, 16> bytes;
};

constexpr Entry pami_ctor{0x3a371b0, {0x4c,0x8b,0xdc,0x49,0x89,0x4b,0x08,0x53,0x57,0x48,0x83,0xec,0x28,0x48,0x8b,0xd9}};
constexpr Entry path_ctor{0x14a6020, {0x48,0x8b,0xc4,0x48,0x89,0x58,0x18,0x48,0x89,0x48,0x08,0x55,0x56,0x57,0x41,0x54}};
constexpr Entry path_dtor{0x3e5fc0, {0x48,0x89,0x5c,0x24,0x10,0x48,0x89,0x74,0x24,0x18,0x57,0x48,0x83,0xec,0x20,0x48}};
constexpr Entry path_assign{0x158cbd0, {0x48,0x89,0x5c,0x24,0x08,0x48,0x89,0x74,0x24,0x10,0x57,0x48,0x83,0xec,0x30,0x4c}};
constexpr Entry pami_load{0x3a37230, {0x48,0x89,0x5c,0x24,0x08,0x48,0x89,0x74,0x24,0x10,0x48,0x89,0x7c,0x24,0x18,0x55}};
constexpr Entry pami_dtor{0x2fe45e0, {0x48,0x89,0x5c,0x24,0x10,0x48,0x89,0x4c,0x24,0x08,0x57,0x48,0x83,0xec,0x20,0x8b}};

template<class Function>
Function target(const Entry& entry) noexcept
{
    std::array<std::uint8_t, 16> observed{};
    return read_bytes(nullptr, image + entry.rva, observed) == observed.size() && observed == entry.bytes
        ? reinterpret_cast<Function>(image + entry.rva) : nullptr;
}

}  // namespace

bool install_nas_water_donors() noexcept
{
    if (attempted.test_and_set(std::memory_order_acq_rel) || !current_nas_water_resources()) {
        return false;
    }
    image = reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr));
    if (!matches_nas_water_queue_image(image, read_bytes, nullptr)) {
        return false;
    }
    api = {
        target<water_pami::Api::EmptyCtor>(pami_ctor), target<water_pami::Api::PathCtor>(path_ctor),
        target<water_pami::Api::PathDtor>(path_dtor), target<water_pami::Api::Assign>(path_assign),
        target<water_pami::Api::Load>(pami_load), target<water_pami::Api::Destroy>(pami_dtor),
        copy_bytes, admit, published, image + 0x6015150, image + 0x6096520,
        image + 0x610edb8, image + 0x601c330,
    };
    if (!api.Complete()) {
        return false;
    }

    const auto init = MH_Initialize();
    if (init != MH_OK && init != MH_ERROR_ALREADY_INITIALIZED) {
        return false;
    }
    const auto queue = reinterpret_cast<void*>(image + nas_water_queue_rva);
    const auto drain = reinterpret_cast<void*>(image + nas_water_drain_rva);
    void* saved_queue = nullptr;
    void* saved_drain = nullptr;
    if (MH_CreateHook(queue, reinterpret_cast<void*>(queue_entry), &saved_queue) != MH_OK) {
        return false;
    }
    if (MH_CreateHook(drain, reinterpret_cast<void*>(drain_entry), &saved_drain) != MH_OK) {
        MH_RemoveHook(queue);
        return false;
    }
    previous_queue = reinterpret_cast<Queue>(saved_queue);
    previous_drain = reinterpret_cast<Drain>(saved_drain);
    if (!previous_queue || !previous_drain) {
        MH_RemoveHook(drain);
        MH_RemoveHook(queue);
        return false;
    }

    // The reader already pinned this module. Preserve the trampolines if a
    // detour could have entered, and publish only after both are installed.
    // Enable only these hooks, leaving the Almanac's queued state alone.
    if (MH_EnableHook(drain) != MH_OK) {
        return false;
    }
    if (MH_EnableHook(queue) != MH_OK) {
        MH_DisableHook(drain);
        return false;
    }
    installed.store(true, std::memory_order_release);
    return true;
}

}  // namespace pywel
