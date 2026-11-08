#pragma once

#include "native_clock.hpp"
#include "seasonal_policy.hpp"

#include <array>
#include <cstdint>
#include <string_view>

namespace pywel {

enum class WaterArchiveRoot { base, dlc_01 };

struct AuthoredWaterIdentity {
    WaterArchiveRoot root;
    std::string_view pami_path;
    std::array<std::uint8_t, 16> scene_uuid;

    bool operator==(const AuthoredWaterIdentity&) const = default;
};

struct WaterSourceBinding {
    // Paths are canonical group 0015 paths from their physical archive root.
    AuthoredWaterIdentity authored;
    AuthoredWaterIdentity registered;
    NativeFieldIdentity registered_field;
};

struct LocatedWaterSite {
    WaterKind kind;
    float world_x;
    float world_z;
    RegionClimate climate;
    float regional_adjustment_c = 0.0f;
    float cold_wave_c = 0.0f;
    float deep_snow_cooling_c = 0.0f;
    std::optional<float> depth_m;
    // Present when the authored placement and native instance can be compared.
    std::optional<WaterSourceBinding> source;
};

struct SeasonWorldSnapshot {
    // Before and after bracket the copies from this field's lifetime.
    NativeFieldCapture field;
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
