#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>

namespace pywel {

enum class Season : std::uint8_t { spring, summer, autumn, winter };
enum class SnowPace : std::uint8_t { slow, normal, fast };
enum class WindRegion : std::uint8_t {
    everywhere, hernand, pailune, demeniss, delesyia, crimson_desert, mountains, desert, settlements, count
};

using RegionalWind = std::array<std::optional<unsigned>, static_cast<std::size_t>(WindRegion::count)>;

inline constexpr unsigned max_calendar_season_days = 365;
inline constexpr unsigned max_wind_percent = 400;
inline constexpr float summer_temperature_shift_c = 4.0f;

struct CalendarSettings {
    // Indexed in the order of Season. Zero skips that season in day mode.
    std::array<unsigned, 4> season_days{30, 30, 30, 30};
    Season first_season = Season::summer;
    unsigned changeover_days = 4;
    std::optional<Season> fixed_season;
    SnowPace snow_pace = SnowPace::normal;
    RegionalWind wind_percent{};

    bool operator==(const CalendarSettings&) const = default;
};

struct SeasonDay {
    unsigned number;
    unsigned length;
    unsigned changeover_days = 0;
};

struct SeasonReading {
    Season season;
    Season previous_season;
    std::optional<SeasonDay> day;
    float changeover;
    float temperature_shift_c;
};

// Day mode needs a confirmed positive game day. Fixed mode has no season day.
std::optional<SeasonReading> read_calendar(
    const CalendarSettings& settings, std::optional<std::int64_t> game_day) noexcept;

}  // namespace pywel
