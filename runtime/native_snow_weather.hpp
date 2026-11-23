#pragma once

#include "almanac_game_build.hpp"
#include "regional_snow.hpp"

namespace pywel {

struct LocalPrecipitation {
    float rain, snow; // Local weather effect strengths, including altitude attenuation.
    bool operator==(const LocalPrecipitation&) const = default;
};

// Supply the build identified by the host and a bounded, read-only provider.
// These observations do not supply a save identity or elapsed weather history.
std::optional<LocalPrecipitation> read_local_precipitation(
    AlmanacGameBuild build, std::uint64_t image, NativeRangeReader read, void* context) noexcept;
// Local highs are in CPU order, including seasonal adjustments and excluding
// the snowpack's own cooling. Position and strengths come from one manager.
std::optional<LocalSnowReading> read_local_snow_weather(AlmanacGameBuild build, std::uint64_t image,
    NativeRangeReader read, void* context, std::span<const float> local_highs) noexcept;
std::optional<SnowRenderTemperatures> read_snow_render_temperatures(
    AlmanacGameBuild build, std::uint64_t image, NativeRangeReader read, void* context) noexcept;

} // namespace pywel
