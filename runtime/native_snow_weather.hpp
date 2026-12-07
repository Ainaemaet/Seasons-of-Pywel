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

struct ParticleWeather {
    std::uint64_t manager;
    LocalPrecipitation amounts;
};

struct PrecipitationEffectSites {
    std::uint32_t rain_getter, snow_getter;
    // The first rain query starts a presentation sample. The trailing helper
    // consumes that sample. Other stock getter consumers forward unchanged.
    std::array<std::uint32_t, 5> rain_returns;
    std::array<std::uint32_t, 2> snow_returns;

    bool permits(std::uint64_t image, std::uint64_t caller, PrecipitationChannel channel) const noexcept;
};

const PrecipitationEffectSites* precipitation_effect_sites(AlmanacGameBuild build) noexcept;
bool matches_weather_effects(AlmanacGameBuild build, std::uint64_t image, NativeRangeReader read, void* context) noexcept;
std::optional<ParticleWeather> read_seasonal_particle_weather(AlmanacGameBuild build,
    std::uint64_t image, NativeRangeReader read, void* context, std::span<const std::uint32_t> stock,
    const SeasonReading& season) noexcept;

// Seasonal cover and settlement-capped depth, in the retained 0..255 units.
// These describe the ground cell, independently of the actor's support surface.
struct SeasonalGroundSnow {
    std::uint8_t cover, depth;
    bool operator==(const SeasonalGroundSnow&) const = default;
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

enum class NasTerrainCover : std::uint8_t { regional, fixed_winter, fixed_stock };

struct NasSnowTextureStamp {
    ResidentClimateTexture texture{};
    ClientFieldOwnerRoute field{};
    std::uint64_t registration = 0;
    std::uint16_t field_index = 0;
    std::uint64_t revision = 0;
    std::uint64_t climate_map = 0, climate_words = 0;
    std::uint64_t terrain_revision = 0;
    NasTerrainCover cover = NasTerrainCover::regional;

    bool grid_is_current(AlmanacGameBuild build, std::uint64_t image, NativeRangeReader read, void* context) const noexcept;
    bool matches(const ResidentClimateTexture& current_texture, const RegisteredFieldDay& current_field,
                 std::uint64_t current_revision) const noexcept {
        return texture.resource && texture == current_texture && field == current_field.route
            && registration == current_field.registration && field_index == current_field.field_index
            && revision == current_revision;
    }
};

// Sparse Nas and Hernand terrain output. File/GPU row zero faces north.
struct NasSnowTextureRows {
    static constexpr std::size_t left = 117, south = 196, side = 17;
    static constexpr std::size_t top = climate_side - south - side, cells = side * side;
    NasSnowTextureStamp stamp{};
    std::bitset<cells> covered;
    std::array<std::array<std::uint8_t, 4>, cells> rgba{};
    std::optional<std::size_t> player_cell;

    bool covers_player_cell() const noexcept {
        return player_cell && *player_cell < covered.size() && covered[*player_cell];
    }
};

// Use only the player-confirmed Nas texture rectangle. A Winter refresh uses
// the admitted cooled red values and clearing it restores all four stock bytes.
void fill_nas_fixed_snow_rows(NasSnowTextureRows& rows,
    std::span<const std::uint32_t> stock, NasTerrainCover cover) noexcept;
std::optional<NasSnowTextureRows> read_nas_fixed_snow_rows(
    std::uint64_t owned_resource, const ActiveClientField& field, std::uint64_t revision,
    std::span<const std::uint32_t> stock, NasTerrainCover cover,
    std::uint64_t image, NativeRangeReader read, void* context) noexcept;

// Updated by the serialized registered-clock callback. History belongs to this
// continuous field stream and only covers locations for which we observed weather.
class FieldSnowSession {
public:
    void clear() noexcept;
    // True on a sample or reset, including a fresh sample at a paused game time.
    bool update(const RegisteredFieldDay& field, std::uint64_t wall_ms, std::uint64_t calendar_revision,
        const std::optional<SeasonReading>& season, std::span<const std::uint32_t> stock,
        AlmanacGameBuild build, std::uint64_t image, NativeRangeReader read, void* context,
        SnowPace pace, std::span<const std::uint16_t> elevations);
    const RegionalSnow* history() const noexcept { return history_ ? &*history_ : nullptr; }
    // The serialized field session owns the rows until it publishes different pixels or loses the grid.
    bool owns_texture_rows(const NasSnowTextureStamp& stamp) const noexcept {
        return display_map_ && display_words_ && stamp.terrain_revision == terrain_revision_
            && stamp.climate_map == display_map_ && stamp.climate_words == display_words_;
    }
    std::optional<FieldClockInstant> sample_time() const noexcept { return sample_time_; }
    const std::optional<NasSnowPosition>& position_sample() const noexcept { return position_; }
    std::optional<SeasonalGroundSnow> ground_at(const ActiveWeatherLayer& world, std::uint64_t map,
        std::uint64_t words, std::uint64_t revision, std::uint64_t wall_ms, float x, float z) const noexcept;
    std::optional<SeasonalGroundSnow> nearby_ground(std::uint64_t revision, std::uint64_t wall_ms) const noexcept;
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
    ActiveWeatherLayer display_world_{};
    std::uint64_t display_map_{}, display_words_{}, terrain_revision_{};
};

#if defined(_WIN32) && defined(PYWEL_SEASONAL_PRECIPITATION)
bool seasonal_precipitation_active() noexcept;
bool seasonal_snow_effect_sampled() noexcept;
#endif

#if defined(_WIN32) && defined(PYWEL_REGIONAL_SNOW)
// Fast rejection for unrelated graphics commands. Never dereference the hint.
std::uint64_t nas_snow_texture_hint() noexcept;
std::span<const std::uint32_t> nas_snow_stock_grid() noexcept;
std::optional<SeasonalGroundSnow> nearby_seasonal_ground() noexcept;
// The renderer supplies a resource it already owns. The captured game addresses
// are compared by value only. This transfers neither COM ownership nor queue state.
std::optional<NasSnowTextureRows> copy_nas_snow_texture_rows(std::uint64_t owned_resource) noexcept;
bool nas_snow_texture_is_current(const NasSnowTextureStamp& stamp) noexcept;
#endif

} // namespace pywel
