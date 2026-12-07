#pragma once

#include "calendar_profile.hpp"

#include "local_profile_windows.hpp"

namespace pywel {

using CalendarProfileFileStatus = LocalProfileFileStatus;

struct CalendarProfileFileResult {
    CalendarProfileFileStatus status;
    CalendarProfileResult profile{};
};

std::filesystem::path module_path(HMODULE module);
CalendarProfileFileResult read_calendar_profile_file(const std::filesystem::path& directory);

}  // namespace pywel
