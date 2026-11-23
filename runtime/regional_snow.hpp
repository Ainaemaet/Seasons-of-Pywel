#pragma once

#include "seasonal_policy.hpp"
#include "native_clock.hpp"
#include "climate_grid.hpp"

#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <unordered_map>
#include <vector>

namespace pywel {

struct SnowLayers {
    float depth;
    float ground_cover;
};

// Conditions covering a complete interval, split at weather or season changes.
struct SnowWeatherInterval {
    std::span<const float> local_highs;
    float precipitation;
    SnowPace pace = SnowPace::normal;
};

struct LocalSnowReading {
    std::size_t cell; // CPU climate order
    float day_high, precipitation;
    std::uint64_t clock, climate_map, words, weather_layer;
    bool accumulate_here = true;
};

struct SnowRenderTemperatures {
    float cover_start, cover_full, depth_start, depth_full;
    bool valid() const noexcept;
    bool operator==(const SnowRenderTemperatures&) const = default;
};

// One world's history in CPU climate order (south first). The owner selects
// the matching save. Historical SNOWMAP1 records contain a time but no save ID.
class RegionalSnow {
public:
    static std::optional<RegionalSnow> start(double game_hour, double dry_hours);
    static std::optional<RegionalSnow> restore(std::span<const std::uint8_t> map,
                                              double expected_hour, double dry_hours);
    static std::optional<RegionalSnow> start(FieldClockInstant time, double dry_hours);
    // The caller selects the map belonging to this save before restoring it.
    static std::optional<RegionalSnow> restore(std::span<const std::uint8_t> map,
                                              FieldClockInstant time, double dry_hours);
    std::vector<std::uint8_t> snapshot() const;

    // This interval must begin at our current time. The caller splits weather
    // changes and supplies local day highs before any snow-depth feedback.
    bool advance(double from, double to, std::span<const float> local_highs,
                 float precipitation, SnowPace pace = SnowPace::normal);
    // A gap in weather observations advances the clock without simulating
    // snow or carrying a dry streak across an unknown interval.
    bool advance(FieldClockInstant from, FieldClockInstant to, std::optional<SnowWeatherInterval> weather);
    // One ordinal per weather update, including missed or unavailable samples.
    // A bounded pair in the same cell estimates the local interval. Movement,
    // missing ticks and clock jumps re-anchor the local precipitation history.
    // A stable regional high can also melt observed snow while walking between
    // cells when its temperature makes the melt rate independent of precipitation.
    bool observe_local(FieldClockInstant time, std::uint64_t ordinal,
        std::optional<LocalSnowReading> reading, SnowPace pace = SnowPace::normal,
        const std::function<float(std::size_t)>& regional_high = {});
    // Prepare matching CPU words and render rows for this field time from
    // an independently observed original upload. The consumer owns publication.
    std::optional<ClimateTransfer> prepare_transfer(FieldClockInstant time,
        std::span<const std::uint8_t> stock, const ClimateUploadObservation& original,
        std::span<const RegionClimate> regions, std::span<const std::uint8_t> depth_limits,
        std::span<const float> winter_reference_highs, bool winter, SnowRenderTemperatures thresholds) const;
    double hour() const noexcept { return hour_; }
    double dry_hours() const noexcept { return dry_; }
    std::span<const SnowLayers> layers() const noexcept { return cells_; }

private:
    RegionalSnow(double hour, double dry);
    bool apply(double to, double hours, std::span<const float> local_highs, float precipitation, SnowPace pace);
    std::optional<FieldClockInstant> field_time_;
    std::optional<LocalSnowReading> last_local_;
    std::uint64_t last_ordinal_{};
    double local_dry_{};
    // Keep sub-texel changes across short updates, including at slow game speeds.
    struct PreciseLayers { double depth, cover; };
    std::unordered_map<std::size_t, PreciseLayers> local_snow_;
    SnowPace last_pace_ = SnowPace::normal;
    double hour_, dry_;
    std::vector<SnowLayers> cells_;
};

// Returns seasonal contributions for temperate terrain. Other regions retain
// their own renderer policy. Depth limits leave the independently tracked
// ground cover intact, including the residual cover throughout a thaw.
std::optional<SnowLayers> regional_snow_cover(SnowLayers pack, RegionClimate region,
    bool winter, float winter_reference_high_c, std::uint8_t depth_limit_percent) noexcept;

// Encode the effective layers into the same first channel used by CPU and terrain.
// The caller has validated the render thresholds and resolved the regional depth cap.
std::uint8_t snow_display_channel(std::uint8_t stock, SnowLayers layers, SnowRenderTemperatures thresholds) noexcept;

// Always compose the display map from the original DDS. Do not feed its
// rendered temperatures back into the next regional weather interval.
std::optional<std::vector<std::uint8_t>> regional_snow_texture(
    std::span<const std::uint8_t> stock_dds, const RegionalSnow& history,
    std::span<const RegionClimate> regions, std::span<const std::uint8_t> depth_limits,
    std::span<const float> winter_reference_highs, bool winter, SnowRenderTemperatures thresholds);

}  // namespace pywel
