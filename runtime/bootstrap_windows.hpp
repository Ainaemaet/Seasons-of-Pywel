#pragma once

#include "calendar_profile.hpp"

#include <cstdint>
#include <filesystem>
#include <span>
#include <string>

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

enum class ClimateImageStatus {
    matching_profile,
    different_base,
    unavailable_range,
    different_profile,
    crypto_error,
};

struct StartupStatus {
    HostStatus host;
    StartupCalendarStatus calendar = StartupCalendarStatus::not_checked;
    CalendarProfileResult profile{{}, {}, 0};
    std::optional<SeasonReading> fixed{};
    // Separate on-disk qualification. Empty means the base profile was refused.
    std::optional<HostStatus> climate_capture{};
    std::optional<ClimateImageStatus> climate_image{};
};

HostStatus inspect_game_file(const std::filesystem::path& image);
const char* describe_host(HostStatus status) noexcept;

// The reader copies into the supplied private buffer and reports the exact
// number of bytes read. Addresses are never dereferenced by the verifier.
using ClimateImageReader = std::size_t (*)(void* context, std::uint64_t address,
                                           std::span<std::uint8_t> destination) noexcept;

ClimateImageStatus inspect_climate_image(std::uint64_t image_base, ClimateImageReader read, void* context);
// Read only from the calling process's main image. The caller first checks
// the corresponding disk profile.
ClimateImageStatus inspect_current_climate_image();

// Check the calendar and D3D12 capture windows only on a matching host.
// Calendar settings come from one bounded regular profile beside the ASI.
// This function reads files and does not attach to the game.
StartupStatus inspect_startup(
    const std::filesystem::path& image, const std::filesystem::path& plugin_directory);
std::string describe_startup(const StartupStatus& status);

}  // namespace pywel
