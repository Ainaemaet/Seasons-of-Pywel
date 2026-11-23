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
private:
    std::optional<RegisteredFieldDay> field_;
    std::optional<RegionalSnow> history_;
    std::optional<FieldClockInstant> sample_time_;
    std::uint64_t generation_{}, last_frame_ms_{}, last_sample_ms_{}, ordinal_{}, revision_{};
};

} // namespace pywel
