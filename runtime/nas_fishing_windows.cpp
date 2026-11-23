#include "nas_fishing_windows.hpp"
#include "nas_water_donors_windows.hpp"
#include "nas_water_reader_windows.hpp"
#include "nas_water_resources_windows.hpp"
#include "native_season_sampler.hpp"

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <intrin.h>
#include <MinHook.h>

#include <atomic>

namespace pywel {
namespace {

using Resident = std::uint64_t (*)(void*, void*, void*, void*);
using Placement = std::uint64_t (*)(void*, void*, void*, void*, std::uintptr_t, void*, void*, void*, void*, void*);
std::atomic<Resident> consider{};
std::atomic<Placement> place{};
NativeRangeReader read_game;
std::uintptr_t game;
std::atomic<bool> ready{};
thread_local bool deciding = false;

std::uintptr_t address(const void* p) noexcept { return reinterpret_cast<std::uintptr_t>(p); }

NasFishingConditions conditions() noexcept
{
    return {current_npc_schedule_season(), current_nas_fishing_cover()};
}

bool is_shipyard(const void* row) noexcept
{
    std::uint32_t key{};
    return read_game(nullptr,address(row),{reinterpret_cast<std::uint8_t*>(&key),sizeof(key)}) == sizeof(key)
        && key == 0x97669a74u;
}

// Nested schedule calls belong to the native decision. Preserve last-error
// both when entering the original and after the policy has read its outputs.
struct Decision {
    DWORD error = GetLastError();
    Decision() noexcept { deciding = true; }
    ~Decision() { deciding = false; SetLastError(error); }
    template<class F> std::uint64_t forward(F original) noexcept {
        SetLastError(error);
        const auto result = original();
        error = GetLastError();
        return result;
    }
};

std::uint64_t resident_entry(void* row, void* actor, void* auxiliary, void* selected) noexcept
{
    const auto original = [&] { return consider.load(std::memory_order_acquire)(row,actor,auxiliary,selected); };
    if (!ready.load(std::memory_order_acquire) || deciding || address(_ReturnAddress()) != game+0x19be281)
        return original();
    Decision decision;
    const auto native = [&] { return decision.forward(original); };
    const auto* catalog = published_climate_catalog();
    if (!catalog || !is_shipyard(row)) return native();
    return catalog->evaluate_resident_angler(game,address(row),address(actor),address(selected),
                                             read_game,nullptr,native,conditions);
}

std::uint64_t placement_entry(void* scheduler, void* record, void* data, void* clock,
    std::uintptr_t flag, void* actor, void* transform, void* selected, void* placed, void* activity) noexcept
{
    const auto original = [&] {
        return place.load(std::memory_order_acquire)(scheduler,record,data,clock,flag,actor,transform,selected,placed,activity);
    };
    if (!ready.load(std::memory_order_acquire) || deciding || (flag & 0xffu) != 1
        || address(_ReturnAddress()) != game+0x2ac4069) return original();
    Decision decision;
    const auto native = [&] { return decision.forward(original); };
    const auto* catalog = published_climate_catalog();
    if (!catalog || !is_shipyard(record)) return native();
    const auto* stack = reinterpret_cast<const NT_TIB*>(NtCurrentTeb());
    const NasAnglerPlacementFrame frame{address(stack->StackLimit),address(stack->StackBase),
        address(transform),address(selected),address(placed),address(activity)};
    return catalog->evaluate_angler_placement(game,address(record),frame,read_game,nullptr,native,conditions);
}

}  // namespace

bool install_nas_fishing(std::uint64_t image, NativeRangeReader read) noexcept
{
    if (!image || !read) return false;
    const auto matches = [&](std::uint32_t offset, const auto& bytes) {
        std::array<std::uint8_t, std::tuple_size_v<std::remove_cvref_t<decltype(bytes)>>> copy{};
        return read(nullptr,image+offset,copy)==copy.size() && copy==bytes;
    };
    constexpr std::array<std::uint8_t,16> resident_start{0x48,0x89,0x5c,0x24,8,0x48,0x89,0x74,0x24,0x10,0x48,0x89,0x7c,0x24,0x20,0x4c};
    constexpr std::array<std::uint8_t,16> placement_start{0x48,0x89,0x5c,0x24,8,0x48,0x89,0x74,0x24,0x18,0x48,0x89,0x7c,0x24,0x20,0x55};
    constexpr std::array<std::uint8_t,9> resident_call{0xe8,0xcf,5,0,0,0x84,0xc0,0x0f,0x85};
    constexpr std::array<std::uint8_t,9> placement_call{0xe8,0xd7,0x6d,0xff,0xff,0x84,0xc0,0x75,0x2a};
    if (!matches(0x19be850,resident_start) || !matches(0x19be27c,resident_call)
        || !matches(0x2abae40,placement_start) || !matches(0x2ac4064,placement_call)) return false;
    game=image;
    read_game=read;
    auto* resident=reinterpret_cast<void*>(image+0x19be850);
    auto* placement=reinterpret_cast<void*>(image+0x2abae40);
    void* first=nullptr;
    void* second=nullptr;
    if (MH_CreateHook(resident,reinterpret_cast<void*>(resident_entry),&first)!=MH_OK) return false;
    if (MH_CreateHook(placement,reinterpret_cast<void*>(placement_entry),&second)!=MH_OK) {
        MH_RemoveHook(resident);
        return false;
    }
    consider.store(reinterpret_cast<Resident>(first),std::memory_order_release);
    place.store(reinterpret_cast<Placement>(second),std::memory_order_release);
    if (!first || !second || MH_EnableHook(resident)!=MH_OK) {
        MH_RemoveHook(placement);
        MH_RemoveHook(resident);
        return false;
    }
    if (MH_EnableHook(placement)!=MH_OK) {
        MH_DisableHook(resident);
        // A resident callback could already be forwarding through first.
        MH_RemoveHook(placement);
        return false;
    }
    ready.store(true,std::memory_order_release);
    return true;
}

}  // namespace pywel
