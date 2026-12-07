#pragma once

#include "seasonal_policy.hpp"

#include <string>
#include <string_view>

namespace pywel {

inline constexpr char water_profile_filename[] = "PywelClimate.water";
inline constexpr std::size_t water_profile_limit = 4096;

std::optional<WaterPreferences> read_water_profile(std::string_view text) noexcept;
std::optional<std::string> serialize_water_profile(const WaterPreferences& preferences);

}  // namespace pywel
