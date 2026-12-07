#pragma once

#include "almanac_game_build.hpp"
#include "calendar_profile.hpp"
#include "native_bytes.hpp"
#include "water_profile.hpp"

#include <cstdint>
#include <filesystem>
#include <span>
#include <string>
#include <string_view>

namespace pywel {

enum class HostStatus {
    matching_disk_profile,
    other_process,
    unreadable,
    wrong_size,
    different_profile,
    crypto_error,
};

enum class StartupCalendarStatus {
    not_checked,
    default_calendar,
    profile_unreadable,
    invalid_profile,
    waiting_for_day,
    fixed_season,
};

enum class StartupWaterStatus {
    not_checked,
    default_water,
    profile_unreadable,
    invalid_profile,
    profile_loaded,
};

enum class LoadedImageStatus {
    matching_profile,
    different_base,
    unavailable_range,
    different_profile,
    crypto_error,
};

using ClimateImageStatus = LoadedImageStatus;

struct StartupStatus {
    HostStatus host;
    StartupCalendarStatus calendar = StartupCalendarStatus::not_checked;
    CalendarProfileResult profile{{}, {}, 0};
    std::optional<SeasonReading> fixed{};
    // Separate on-disk qualification. Empty means the base profile was refused.
    std::optional<HostStatus> climate_capture{};
    std::optional<ClimateImageStatus> climate_image{};
    std::optional<LoadedImageStatus> field_image{};
    std::string startup_witness{};
    StartupWaterStatus water = StartupWaterStatus::not_checked;
    std::optional<WaterPreferences> water_preferences{};
    std::string_view almanac_status{};
    std::string_view nas_water_status{};
    std::string_view season_sampler_status{};
    std::string_view fishing_status{};
    std::optional<AlmanacGameBuild> updated_almanac_profile{};
};

HostStatus inspect_game_file(const std::filesystem::path& image);
const char* describe_host(HostStatus status) noexcept;

// Addresses are never dereferenced by the verifier.
ClimateImageStatus inspect_climate_image(std::uint64_t image_base, NativeRangeReader read, void* context);
// Read only from the calling process's main image. The caller first checks
// the corresponding disk profile.
ClimateImageStatus inspect_current_climate_image();
LoadedImageStatus inspect_field_image(std::uint64_t image_base, NativeRangeReader read, void* context);
LoadedImageStatus inspect_current_field_image();
// Fingerprint of the direct Almanac render routes. The caller still
// needs a qualified game callback and an exclusive retirement interval.
std::optional<AlmanacGameBuild> inspect_updated_almanac_file(const std::filesystem::path& image);
LoadedImageStatus inspect_almanac_image(std::uint64_t image_base, NativeRangeReader read, void* context,
                                       AlmanacGameBuild build = AlmanacGameBuild::steam_26480954);
LoadedImageStatus inspect_current_almanac_image(AlmanacGameBuild build = AlmanacGameBuild::steam_26480954);

// Qualify the copied return frames of the pinned deferred proxy loader.
struct StartupLoaderRoute {
    std::string_view description;
    std::size_t origin_frame = 0;
};
StartupLoaderRoute inspect_loader_route(std::uint64_t loader_base, std::span<void* const> frames,
                                       NativeRangeReader read, void* context);
bool matches_almanac_startup(const StartupLoaderRoute& route, std::span<void* const> frames,
                             std::uint64_t game_base,
                             AlmanacGameBuild build = AlmanacGameBuild::steam_26480954) noexcept;
bool matches_27031466_startup_site(std::uint64_t game_base, NativeRangeReader read, void* context) noexcept;
std::string describe_current_startup_witness(std::span<void* const> frames, const void* direct_caller,
                                             bool* qualified_almanac_startup = nullptr,
                                             AlmanacGameBuild build = AlmanacGameBuild::steam_26480954);

// Check the local profiles and D3D12 capture windows only on a matching host.
// Calendar and water settings come from separate bounded files beside the ASI.
// This function reads files and does not attach to the game.
StartupStatus inspect_startup(
    const std::filesystem::path& image, const std::filesystem::path& plugin_directory);
std::string describe_startup(const StartupStatus& status);

}  // namespace pywel
