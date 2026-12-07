#pragma once

#include "almanac_game_build.hpp"
#include "calendar.hpp"
#include "native_bytes.hpp"

namespace pywel {

inline constexpr std::uint32_t steam_26776744_climate_sampler = 0x2931bd0;
inline constexpr std::uint32_t steam_26776744_climate_grid_table = 0x5f19db0;
inline constexpr std::uint32_t steam_27031466_climate_sampler = 0x2a53ab0;
inline constexpr std::uint32_t steam_27031466_climate_grid_table = 0x60a6830;

bool matches_steam_26776744_climate_sampler(std::uint64_t image, NativeRangeReader read, void* context) noexcept;
bool matches_steam_27031466_climate_sampler(std::uint64_t image, NativeRangeReader read, void* context) noexcept;
struct WorldClimateGridLayout {
    std::uint64_t words;
    float spacing_x, spacing_z;
};
struct ActiveWeatherLayer {
    std::uint64_t root{}, core{}, manager{}, layers{}, weather{};
    bool operator==(const ActiveWeatherLayer&) const = default;
};
std::optional<ActiveWeatherLayer> read_weather_layer(
    AlmanacGameBuild build, std::uint64_t image, NativeRangeReader read, void* context) noexcept;
// Borrowed identities from the loaded world's named reference. The graphics consumer
// must already own any D3D12 resource it compares with this observation.
struct ResidentClimateTexture {
    ActiveWeatherLayer world;
    std::uint64_t name, text, owner, graphics, resource;
    bool operator==(const ResidentClimateTexture&) const = default;
};
std::optional<ResidentClimateTexture> read_resident_climate_texture(
    AlmanacGameBuild build, std::uint64_t image, NativeRangeReader read, void* context) noexcept;
bool is_steam_26776744_world_climate_grid(
    std::uint64_t image, std::uint64_t grid, NativeRangeReader read, void* context,
    WorldClimateGridLayout* layout = nullptr) noexcept;
bool is_world_climate_grid(
    AlmanacGameBuild build, std::uint64_t image, std::uint64_t grid, NativeRangeReader read, void* context,
    WorldClimateGridLayout* layout = nullptr) noexcept;

// The native sampler's first output is the daily high in degrees Celsius.
bool apply_season_to_day_high(float& native_high, const SeasonReading& calendar,
                              std::optional<std::array<float, 2>> world_position_xz = std::nullopt) noexcept;

#ifdef _WIN32
enum class NativeSeasonInstallation { unavailable, fixed, fixed_and_automatic };
enum class NativeSeasonSamplerStatus {
    unavailable, clock_unavailable, waiting_for_day, waiting_for_sample, sampled,
    snow_sample_refused, snow_sampled, terrain_copy_recorded, waiting_for_terrain
};
struct NativeSeasonObservation {
    NativeSeasonSamplerStatus status;
    std::uint32_t game_day = 0;
    std::optional<Season> season{};
};
NativeSeasonInstallation install_native_season_sampler(
    AlmanacGameBuild build, const std::optional<CalendarSettings>& startup) noexcept;
NativeSeasonObservation observe_native_season();
const char* native_field_clock_status() noexcept;
std::optional<Season> current_npc_schedule_season() noexcept;
bool fixed_winter_texture_requested() noexcept;
std::optional<SeasonReading> current_water_resource_season() noexcept;
int last_nas_climate_texture_request() noexcept;
#endif

}  // namespace pywel
