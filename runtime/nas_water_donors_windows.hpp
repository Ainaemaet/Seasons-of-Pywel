#pragma once

#include "almanac_game_build.hpp"

namespace pywel {

// Prepare the paired private PAMI references. A saved Solid choice at native
// height also permits preparation of an unregistered candidate.
struct WaterPreferences;
bool install_nas_water_donors(AlmanacGameBuild build, bool prepare_solid, bool live_changes) noexcept;
const char* nas_water_profile_status() noexcept;
void request_nas_water_profile(const WaterPreferences& preferences) noexcept;

}  // namespace pywel
