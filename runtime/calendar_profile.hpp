#pragma once

#include "calendar.hpp"

#include <cstddef>
#include <iosfwd>
#include <string>
#include <string_view>

namespace pywel {

inline constexpr char calendar_profile_filename[] = "PywelClimate.calendar";
inline constexpr std::size_t calendar_profile_limit = 4096;

struct CalendarProfileResult {
    std::optional<CalendarSettings> settings;
    std::string_view error;
    std::size_t line;
};

CalendarProfileResult read_calendar_profile(std::istream& input);
std::optional<std::string> serialize_calendar_profile(const CalendarSettings& settings);

}  // namespace pywel
