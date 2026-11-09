#pragma once

#include "calendar_profile.hpp"

#include <filesystem>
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

struct StartupStatus {
    HostStatus host;
    StartupCalendarStatus calendar = StartupCalendarStatus::not_checked;
    CalendarProfileResult profile{{}, {}, 0};
    std::optional<SeasonReading> fixed{};
    // Separate on-disk qualification. Empty means the base profile was refused.
    std::optional<HostStatus> climate_capture{};
};

HostStatus inspect_game_file(const std::filesystem::path& image);
const char* describe_host(HostStatus status) noexcept;

// Check the calendar and D3D12 capture windows only on a matching host.
// Calendar settings come from one bounded regular profile beside the ASI.
// This function reads files and does not attach to the game.
StartupStatus inspect_startup(
    const std::filesystem::path& image, const std::filesystem::path& plugin_directory);
std::string describe_startup(const StartupStatus& status);

}  // namespace pywel
