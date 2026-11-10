#pragma once

#include "calendar.hpp"

#include <cstddef>
#include <optional>
#include <span>
#include <vector>

namespace pywel {

enum class RegionClimate { unknown, temperate, arid, native_permanent_cold };

struct RegionalTemperature {
    float authored_high_c;
    RegionClimate climate;
    float regional_adjustment_c = 0.0f;
    float cold_wave_c = 0.0f;
    float deep_snow_cooling_c = 0.0f;
};

// Region identity and cooling contributions come from qualified callers.
std::optional<float> compose_day_high(
    const SeasonReading& calendar, const RegionalTemperature& inputs) noexcept;

enum class WaterKind { unknown, lake_or_pond, river, swamp, sea };
enum class IceCover { open, thin, thick, solid };

inline constexpr double max_water_level_offset = 3.0;

// An unavailable result leaves any currently committed water state alone.
std::optional<IceCover> choose_auto_ice(
    Season season, WaterKind kind, std::optional<float> high_c,
    std::optional<float> depth_m = std::nullopt) noexcept;

struct WaterSite {
    WaterKind kind;
    std::optional<float> high_c;
    std::optional<float> depth_m;
};

struct WaterContact {
    std::size_t first;
    std::size_t second;
};

// Contacts are supplied by a qualified spatial join in one world. A bad index
// rejects the snapshot. A missing site result preserves its committed state.
std::optional<std::vector<std::optional<IceCover>>> choose_connected_auto_ice(
    Season season, std::span<const WaterSite> sites, std::span<const WaterContact> contacts);

}  // namespace pywel
