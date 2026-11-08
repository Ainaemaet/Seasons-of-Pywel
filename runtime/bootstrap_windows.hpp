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
};

HostStatus inspect_game_file(const std::filesystem::path& image);
const char* describe_host(HostStatus status) noexcept;

// Inspect the calendar only on a matching host. This reads one bounded
// regular profile beside the ASI and does not query a native field.
StartupStatus inspect_startup(
    const std::filesystem::path& image, const std::filesystem::path& plugin_directory);
std::string describe_startup(const StartupStatus& status);

}  // namespace pywel
