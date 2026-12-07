#include "nas_fishing_windows.hpp"
#include "calendar_profile.hpp"
#include "nas_fishing_sites.hpp"
#include "nas_water_donors_windows.hpp"
#include "nas_water_reader_windows.hpp"
#include "nas_water_resources_windows.hpp"
#include "native_season_sampler.hpp"
#include "nas_diagnostics.hpp"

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
const NasFishingSites* sites;
std::atomic<bool> ready{};
thread_local bool deciding = false;

std::uintptr_t address(const void* p) noexcept { return reinterpret_cast<std::uintptr_t>(p); }

NasFishingConditions conditions() noexcept
{
    const auto& profiles = calendar_profile_saves();
    const auto revision = profiles.revision();
    auto result = current_nas_fishing_conditions(current_npc_schedule_season());
    if (profiles.revision() != revision) return {};
    result.calendar_revision = revision;
    return result;
}

bool is_shipyard(const void* row) noexcept
{
    std::uint32_t key{};
    return read_game(nullptr,address(row),{reinterpret_cast<std::uint8_t*>(&key),sizeof(key)}) == sizeof(key)
        && key == 0x97669a74u;
}
void report_decision(unsigned kind,std::uintptr_t row,std::uintptr_t actor,
                     std::uint64_t native,std::uint64_t result,const NasFishingConditions& state) noexcept
{
    const std::array<std::uint64_t,10> values{kind,row,actor,native,result,
        state.season?static_cast<unsigned>(*state.season):~0u,
        state.pool_ice?static_cast<unsigned>(*state.pool_ice):~0u,
        state.calendar_revision,state.resident_cover_revision,state.authored_cover_revision};
    nas_diagnostics::history.offer(nas_diagnostics::Kind::terrain_route,81,values,0,GetTickCount64(),GetCurrentThreadId());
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
    if (!ready.load(std::memory_order_acquire) || deciding
        || address(_ReturnAddress()) != game + sites->resident.return_address())
        return original();
    Decision decision;
    std::uint64_t native_result=0;
    const auto native = [&] { return native_result=decision.forward(original); };
    const auto* catalog = published_climate_catalog();
    if (!catalog || !is_shipyard(row)) return native();
    NasFishingConditions state;
    const auto observed_conditions=[&]{return state=conditions();};
    const auto result=catalog->evaluate_resident_angler(game,address(row),address(actor),address(selected),
                                             read_game,nullptr,native,observed_conditions);
    report_decision(0,address(row),address(actor),native_result,result,state);
    return result;
}

std::uint64_t placement_entry(void* scheduler, void* record, void* data, void* clock,
    std::uintptr_t flag, void* actor, void* transform, void* selected, void* placed, void* activity) noexcept
{
    const auto original = [&] {
        return place.load(std::memory_order_acquire)(scheduler,record,data,clock,flag,actor,transform,selected,placed,activity);
    };
    if (!ready.load(std::memory_order_acquire) || deciding || (flag & 0xffu) != 1
        || address(_ReturnAddress()) != game + sites->placement.return_address()) return original();
    Decision decision;
    std::uint64_t native_result=0;
    const auto native = [&] { return native_result=decision.forward(original); };
    const auto* catalog = published_climate_catalog();
    if (!catalog || !is_shipyard(record)) return native();
    const auto* stack = reinterpret_cast<const NT_TIB*>(NtCurrentTeb());
    const NasAnglerPlacementFrame frame{address(stack->StackLimit),address(stack->StackBase),
        address(transform),address(selected),address(placed),address(activity)};
    NasFishingConditions state;
    const auto observed_conditions=[&]{return state=conditions();};
    const auto result=catalog->evaluate_angler_placement(game,address(record),frame,read_game,nullptr,native,observed_conditions);
    report_decision(1,address(record),address(actor),native_result,result,state);
    return result;
}

}  // namespace

bool install_nas_fishing(AlmanacGameBuild build, std::uint64_t image, NativeRangeReader read) noexcept
{
    const auto* selected_sites = nas_fishing_sites(build);
    if (!selected_sites || !selected_sites->match(image, read)) return false;
    sites=selected_sites;
    game=image;
    read_game=read;
    auto* resident=reinterpret_cast<void*>(image+sites->resident.entry);
    auto* placement=reinterpret_cast<void*>(image+sites->placement.entry);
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
    const std::array<std::uint64_t,5> installed{1,sites->resident.entry,sites->resident.call,sites->placement.entry,sites->placement.call};
    nas_diagnostics::history.offer(nas_diagnostics::Kind::terrain_route,80,installed,0,GetTickCount64(),GetCurrentThreadId());
    return true;
}

}  // namespace pywel
