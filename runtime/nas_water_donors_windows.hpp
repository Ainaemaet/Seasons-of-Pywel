#pragma once

#include "almanac_game_build.hpp"
#include "nas_water_assets.hpp"
#include "nas_angler_schedule.hpp"
#include "seasonal_policy.hpp"

namespace pywel {

// Prepare the paired private PAMI references. A saved Solid choice at native
// height also permits preparation of an unregistered candidate.
bool install_nas_water_donors(AlmanacGameBuild build, bool prepare_solid, bool live_changes) noexcept;
#ifdef PYWEL_NAS_FISHING
bool start_nas_fishing_schedule(AlmanacGameBuild build) noexcept;
#endif
const char* nas_water_profile_status() noexcept;
std::optional<IceCover> observed_nas_resident_river() noexcept;
NasFishingConditions current_nas_fishing_conditions(std::optional<Season> season) noexcept;
std::optional<NasWaterStartupIce> nas_river_profile_selection() noexcept;
void request_nas_water_profile(const WaterPreferences& preferences) noexcept;

}  // namespace pywel
