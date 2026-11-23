#pragma once

#include "almanac_game_build.hpp"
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

// Updated by the serialized registered-clock callback. History belongs to this
// continuous field stream and only covers locations for which we observed weather.
class FieldSnowSession {
public:
    void clear() noexcept;
    void update(const RegisteredFieldDay& field, std::uint64_t wall_ms, std::uint64_t calendar_revision,
        const std::optional<SeasonReading>& season, std::span<const std::uint32_t> stock,
        AlmanacGameBuild build, std::uint64_t image, NativeRangeReader read, void* context);
    const RegionalSnow* history() const noexcept { return history_ ? &*history_ : nullptr; }
    std::optional<FieldClockInstant> sample_time() const noexcept { return sample_time_; }
    // Called only for a named 80-unit map by the game's snow presentation queries.
    std::optional<float> snow_sample(std::uint64_t map, std::uint64_t words, std::uint64_t revision,
        std::uint64_t wall_ms, std::span<const std::uint32_t> stock, float x, float z,
        float uncooled_high, float seasonal_high) const noexcept;
private:
    std::optional<RegisteredFieldDay> field_;
    std::optional<RegionalSnow> history_;
    std::optional<FieldClockInstant> sample_time_;
    std::uint64_t generation_{}, last_frame_ms_{}, last_sample_ms_{}, ordinal_{}, revision_{};
    std::bitset<81> observed_;
    std::array<std::uint8_t, 81> display_{};
    std::uint64_t display_map_{}, display_words_{};
};

} // namespace pywel
