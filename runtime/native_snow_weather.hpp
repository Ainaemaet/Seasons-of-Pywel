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

// Only marked texels belong to the local snow simulation. File/GPU row 307
// corresponds to CPU row 204. Each marked pixel includes all four RGBA bytes.
struct NasSnowTextureRows {
    static constexpr std::size_t left = 125, top = 307, side = 9;
    std::bitset<side * side> covered;
    std::array<std::array<std::uint8_t, 4>, side * side> rgba{};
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
        SnowPace pace = SnowPace::normal);
    const RegionalSnow* history() const noexcept { return history_ ? &*history_ : nullptr; }
    std::optional<FieldClockInstant> sample_time() const noexcept { return sample_time_; }
    const std::optional<NasSnowPosition>& position_sample() const noexcept { return position_; }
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
    std::bitset<81> observed_;
    std::array<std::uint8_t, 81> display_{};
    ActiveWeatherLayer display_world_{};
    std::uint64_t display_map_{}, display_words_{};
};

#if defined(_WIN32) && defined(PYWEL_REGIONAL_SNOW)
// Fast rejection for unrelated graphics commands. Never dereference the hint.
std::uint64_t nas_snow_texture_hint() noexcept;
std::span<const std::uint32_t> nas_snow_stock_grid() noexcept;
// The renderer supplies a resource it already owns. The captured game addresses
// are compared by value only. This transfers neither COM ownership nor queue state.
std::optional<NasSnowTextureRows> copy_nas_snow_texture_rows(std::uint64_t owned_resource) noexcept;
#endif

} // namespace pywel
