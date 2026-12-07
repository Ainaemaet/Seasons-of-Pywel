#pragma once

#include <array>
#include <atomic>
#include <cstdint>

namespace pywel {

enum class NasResidentWitness : unsigned {
    queue_hook,
    queue_caller,
    queue_thread,
    queue_world,
    queue_stable,
    river_candidate,
    river_capture,
    river_ready,
    curtain_capture,
    field_clock,
    field_registered,
    snow_history,
    snow_texture,
    snow_observers,
    snow_copy_target,
    snow_barrier_target,
    river_uuid,
    river_type,
    river_local,
    river_members,
    river_mesh,
    river_reference,
    river_initialized,
    ice_movement_query,
    ice_movement_dry,
    winter_climate_filename,
    manual_snow_owner,
    manual_snow_rows,
    count
};

inline constexpr std::array nas_resident_witness_messages{
    "Nas witness: Water queue callback observed",
    "Nas witness: Water queue callsite matched",
    "Nas witness: Water queue game thread matched",
    "Nas witness: Water queue World ownership matched",
    "Nas witness: Water queue ownership stable across update",
    "Nas witness: Nas river Scene shape matched",
    "Nas witness: Nas river Scene lease captured",
    "Nas witness: Nas river Scene lease ready",
    "Nas witness: Nas waterfall Scene lease captured",
    "Nas witness: Climate field clock producer matched",
    "Nas witness: Climate field ownership stable across update",
    "Nas witness: Nas terrain history is available",
    "Nas witness: Named climate texture owner matched",
    "Nas witness: Climate texture command observers armed",
    "Nas witness: Game copy matched the named climate texture",
    "Nas witness: Game barrier matched the named climate texture",
    "Nas witness: Nas river initializer placement UUID matched",
    "Nas witness: Nas river initializer live Scene type matched",
    "Nas witness: Nas river initializer local transform is valid",
    "Nas witness: Nas river initializer component array matched",
    "Nas witness: Nas river initializer Mesh type matched",
    "Nas witness: Nas river initializer original PAMI reference matched",
    "Nas witness: Nas river initializer Mesh readiness matched",
    "Nas witness: Natural water movement query observed",
    "Nas witness: Completed Nas ice released water movement",
    "Nas witness: Game requested the Nas Winter climate file",
    "Nas witness: Fixed season matched the resident terrain owner",
    "Nas witness: Clock-independent fixed season prepared terrain rows",
};
static_assert(nas_resident_witness_messages.size() == static_cast<unsigned>(NasResidentWitness::count));
static_assert(nas_resident_witness_messages.size() < 32);

inline std::atomic<std::uint32_t> nas_resident_witnesses{};

inline void record_nas_resident_witness(NasResidentWitness event) noexcept
{
    const auto bit = std::uint32_t{1} << static_cast<unsigned>(event);
    if (!(nas_resident_witnesses.load(std::memory_order_relaxed) & bit)) {
        nas_resident_witnesses.fetch_or(bit, std::memory_order_relaxed);
    }
}

}  // namespace pywel
