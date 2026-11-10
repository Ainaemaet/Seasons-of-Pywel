#pragma once

#include "calendar_profile.hpp"

#include <filesystem>
#include <windows.h>

namespace pywel {

enum class CalendarProfileFileStatus { missing, unreadable, invalid, loaded };

struct CalendarProfileFileResult {
    CalendarProfileFileStatus status;
    CalendarProfileResult profile{};
};

std::filesystem::path module_path(HMODULE module);
CalendarProfileFileResult read_calendar_profile_file(const std::filesystem::path& directory);

}  // namespace pywel
