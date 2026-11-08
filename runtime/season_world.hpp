#pragma once

#include "native_clock.hpp"
#include "seasonal_policy.hpp"

#include <cstdint>

namespace pywel {

struct LocatedWaterSite {
    WaterKind kind;
    float world_x;
    float world_z;
    RegionClimate climate;
    float regional_adjustment_c = 0.0f;
    float cold_wave_c = 0.0f;
    float deep_snow_cooling_c = 0.0f;
    std::optional<float> depth_m;
};

struct SeasonWorldSnapshot {
    // Both witnesses come from the same qualified loaded field. The native
    // formatter can return day one at noon when no world clock is available.
    bool field_loaded;
    std::optional<NativeClockReading> clock;
    std::span<const std::uint32_t> baseline_climate;
    std::span<const LocatedWaterSite> water;
    std::span<const WaterContact> contacts;
    // A present index is a qualified upstream feed, never the receiving pool.
    std::span<const std::optional<std::size_t>> upstream_feeds;
};

enum class CurtainCover { flowing, frozen };

struct SeasonWorldPlan {
    SeasonReading calendar;
    std::vector<std::optional<IceCover>> water;
    std::vector<std::optional<CurtainCover>> curtains;
};

// Produces desired states only. The game adapter owns snapshot qualification
// and publication of paired graphics and physics changes.
std::optional<SeasonWorldPlan> evaluate_season_world(
    const CalendarSettings& settings, const SeasonWorldSnapshot& snapshot);

}  // namespace pywel
