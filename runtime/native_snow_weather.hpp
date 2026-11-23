#pragma once

#include "almanac_game_build.hpp"
#include "native_season_sampler.hpp"
#include "nas_snow_cadence.hpp"
#include "regional_snow.hpp"
#include <bitset>

namespace pywel {

struct LocalPrecipitation {
    float rain, snow; // Local weather effect strengths, including altitude attenuation.
    bool operator==(const LocalPrecipitation&) const = default;
};

enum class PrecipitationChannel { rain, snow };

struct StormFog {
    std::uint64_t atmosphere_slot, atmosphere;
    float stock, density;
};

struct WindProjection {
    float stock, regional;
};

struct ParticleWeather {
    std::uint64_t manager;
    std::optional<LocalPrecipitation> amounts;
    std::optional<float> heavy_snow_wind;
    std::optional<StormFog> fog;
    std::optional<WindProjection> regional_wind;
};

constexpr std::uint32_t steam_26776744_rain_amount = 0x41471b0;
constexpr std::uint32_t steam_26776744_snow_amount = 0x4147260;
constexpr std::uint32_t steam_26776744_weather_effect_wind = 0x4147310;
constexpr std::uint32_t steam_26776744_heavy_snow_wind_return = 0xe9e175;
constexpr std::uint32_t steam_26776744_weather_rain_start = 0xe9de21;
constexpr std::uint32_t steam_26776744_weather_rain_end = 0xe9e6ff;
constexpr std::uint32_t steam_26776744_render_rain_return = 0x41406c0;
constexpr std::uint32_t steam_26776744_render_wind_return = 0x41406cc;
constexpr std::uint32_t steam_26776744_atmosphere_record = 0x4140990;
constexpr std::uint32_t steam_26776744_atmosphere_return = 0x41413a4;
constexpr std::size_t steam_26776744_atmosphere_fog_index = 0x5c / sizeof(float);
bool matches_steam_26776744_weather_effects(std::uint64_t image, NativeRangeReader read, void* context) noexcept;
bool matches_steam_26776744_heavy_snow_wind(std::uint64_t image, NativeRangeReader read, void* context) noexcept;
bool matches_steam_26776744_render_weather(std::uint64_t image, NativeRangeReader read, void* context) noexcept;
bool matches_steam_26776744_storm_fog(std::uint64_t image, NativeRangeReader read, void* context) noexcept;
std::optional<float> storm_fog_density(const StormFog& fog, std::uint64_t slot, float native_density,
    NativeRangeReader read, void* context) noexcept;
bool is_weather_effect_query(std::uint64_t image, std::uint64_t caller, PrecipitationChannel channel) noexcept;
unsigned local_wind_percent(const RegionalWind& wind, std::uint8_t membership) noexcept;
std::optional<float> particle_wind(const ParticleWeather& weather, float native_wind, bool storm) noexcept;
std::optional<ParticleWeather> read_seasonal_particle_weather(AlmanacGameBuild build,
    std::uint64_t image, NativeRangeReader read, void* context, std::span<const std::uint32_t> stock,
    const SeasonReading& season, const RegionalWind& wind = {}, std::span<const std::uint8_t> regions = {}) noexcept;

// Seasonal cover and settlement-capped depth, in the retained 0..255 units.
// These describe the ground cell, independently of the actor's support surface.
struct SeasonalGroundSnow {
    std::uint8_t cover, depth;
    bool operator==(const SeasonalGroundSnow&) const = default;
};

struct SeasonalFieldWeather {
    LocalPrecipitation precipitation;
    float day_high;
    std::optional<SeasonalGroundSnow> ground;
    bool projected_precipitation{};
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

// Sparse Nas and Hernand terrain output. File/GPU row zero faces north.
struct NasSnowTextureRows {
    static constexpr std::size_t left = 117, south = 196, side = 17;
    static constexpr std::size_t top = climate_side - south - side, cells = side * side;
    std::bitset<cells> covered;
    std::array<std::array<std::uint8_t, 4>, cells> rgba{};
};

// Updated by the serialized registered-clock callback. History belongs to this
// continuous field stream and only covers locations for which we observed weather.
class FieldSnowSession {
public:
    void clear() noexcept;
    // True on a sample or reset, including a fresh sample at a paused game time.
    bool update(const RegisteredFieldDay& field, std::uint64_t wall_ms, std::uint64_t calendar_revision,
        const std::optional<SeasonReading>& season, std::span<const std::uint32_t> stock,
        AlmanacGameBuild build, std::uint64_t image, NativeRangeReader read, void* context,
        SnowPace pace = SnowPace::normal, std::span<const std::uint16_t> elevations = {},
        bool seasonal_precipitation = false);
    const RegionalSnow* history() const noexcept { return history_ ? &*history_ : nullptr; }
    std::optional<FieldClockInstant> sample_time() const noexcept { return sample_time_; }
    const std::optional<NasSnowPosition>& position_sample() const noexcept { return position_; }
    std::optional<SeasonalGroundSnow> ground_at(const ActiveWeatherLayer& world, std::uint64_t map,
        std::uint64_t words, std::uint64_t revision, std::uint64_t wall_ms, float x, float z) const noexcept;
    std::optional<SeasonalGroundSnow> nearby_ground(std::uint64_t revision, std::uint64_t wall_ms) const noexcept;
    std::optional<SeasonalFieldWeather> nearby_weather(const ActiveWeatherLayer& world,
        std::uint64_t revision, std::uint64_t wall_ms) const noexcept;
    // Called only for a named 80-unit map by the game's snow presentation queries.
    std::optional<float> snow_sample(std::uint64_t map, std::uint64_t words, std::uint64_t revision,
        std::uint64_t wall_ms, std::span<const std::uint32_t> stock, float x, float z,
        float uncooled_high, float seasonal_high) const noexcept;
    std::optional<NasSnowTextureRows> texture_rows(std::uint64_t owned_resource, std::uint64_t revision,
        std::uint64_t wall_ms, std::span<const std::uint32_t> stock, AlmanacGameBuild build,
        std::uint64_t image, NativeRangeReader read, void* context) const noexcept;
private:
    std::optional<NasSnowPosition> position_;
    std::optional<RegisteredFieldDay> field_;
    std::optional<RegionalSnow> history_;
    std::optional<FieldClockInstant> sample_time_;
    std::uint64_t generation_{}, last_frame_ms_{}, last_sample_ms_{}, ordinal_{}, revision_{};
    std::bitset<NasSnowTextureRows::cells> observed_;
    std::bitset<NasSnowTextureRows::cells> blanket_, restoration_footprint_;
    std::array<std::uint8_t, NasSnowTextureRows::cells> display_{};
    std::array<SeasonalGroundSnow, NasSnowTextureRows::cells> ground_{};
    std::bitset<NasSnowTextureRows::cells> ground_valid_;
    std::optional<std::array<float, 2>> camera_xz_;
    std::optional<SeasonalFieldWeather> weather_;
    ActiveWeatherLayer weather_world_{};
    ActiveWeatherLayer display_world_{};
    std::uint64_t display_map_{}, display_words_{};
};

#if defined(_WIN32) && defined(PYWEL_REGIONAL_SNOW)
// Fast rejection for unrelated graphics commands. Never dereference the hint.
std::uint64_t nas_snow_texture_hint() noexcept;
std::span<const std::uint32_t> nas_snow_stock_grid() noexcept;
std::optional<SeasonalFieldWeather> nearby_seasonal_weather() noexcept;
// The renderer supplies a resource it already owns. The captured game addresses
// are compared by value only. This transfers neither COM ownership nor queue state.
std::optional<NasSnowTextureRows> copy_nas_snow_texture_rows(std::uint64_t owned_resource) noexcept;
#endif

} // namespace pywel
