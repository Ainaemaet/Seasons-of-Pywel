#include "calendar.hpp"

#include <cmath>
#include <iostream>
#include <limits>
#include <stdexcept>

namespace {

using pywel::CalendarSettings;
using pywel::Season;
using pywel::read_calendar;

void require(bool condition, const char* message)
{
    if (!condition) {
        throw std::runtime_error(message);
    }
}

void check_day(const CalendarSettings& settings, std::int64_t game_day, Season season,
               Season previous, unsigned day, unsigned length, float weight, float shift)
{
    const auto reading = read_calendar(settings, game_day);
    require(reading && reading->day, "expected a confirmed season day");
    require(reading->season == season && reading->previous_season == previous,
            "wrong current or previous season");
    require(reading->day->number == day && reading->day->length == length, "wrong day or season length");
    require(std::abs(reading->changeover - weight) < 0.0001f, "wrong changeover");
    require(std::abs(reading->temperature_shift_c - shift) < 0.0001f, "wrong temperature shift");
}

void check_default_cycle()
{
    constexpr CalendarSettings defaults;
    struct Quarter {
        Season current;
        Season previous;
        std::array<float, 4> shifts;
    };
    constexpr Quarter expected[]{
        {Season::summer, Season::spring, {-3.5f, -1.0f, 1.5f, 4.0f}},
        {Season::autumn, Season::summer, {1.0f, -2.0f, -5.0f, -8.0f}},
        {Season::winter, Season::autumn, {-12.0f, -16.0f, -20.0f, -24.0f}},
        {Season::spring, Season::winter, {-19.5f, -15.0f, -10.5f, -6.0f}},
    };
    for (std::int64_t game_day = 1; game_day <= 480; ++game_day) {
        const auto year_day = static_cast<unsigned>((game_day - 1) % 120);
        const auto& quarter = expected[year_day / 30];
        const auto day = year_day % 30 + 1;
        const auto index = day < 4 ? day - 1 : 3;
        check_day(defaults, game_day, quarter.current, quarter.previous, day, 30,
                  static_cast<float>(index + 1) / 4.0f, quarter.shifts[index]);
    }
}

void check_settings_edges()
{
    CalendarSettings settings;
    settings.season_days = {0, 0, 2, 3};
    settings.changeover_days = 9;
    check_day(settings, 1, Season::autumn, Season::winter, 1, 2, 0.5f, -16.0f);
    check_day(settings, 2, Season::autumn, Season::winter, 2, 2, 1.0f, -8.0f);
    check_day(settings, 3, Season::winter, Season::autumn, 1, 3, 1.0f / 3.0f, -40.0f / 3.0f);
    check_day(settings, 6, Season::autumn, Season::winter, 1, 2, 0.5f, -16.0f);
    settings.first_season = Season::winter;
    check_day(settings, 1, Season::winter, Season::autumn, 1, 3, 1.0f / 3.0f, -40.0f / 3.0f);
    check_day(settings, 4, Season::autumn, Season::winter, 1, 2, 0.5f, -16.0f);
    settings.changeover_days = 0;
    check_day(settings, 1, Season::winter, Season::autumn, 1, 3, 1.0f, -24.0f);

    settings.season_days = {365, 0, 0, 0};
    settings.changeover_days = std::numeric_limits<unsigned>::max();
    check_day(settings, 365, Season::spring, Season::spring, 365, 365, 1.0f, -6.0f);
    check_day(settings, 366, Season::spring, Season::spring, 1, 365, 1.0f / 365.0f, -6.0f);
    // INT64_MAX modulo 365 is 292, so its one-based season day is 292.
    check_day(settings, std::numeric_limits<std::int64_t>::max(),
              Season::spring, Season::spring, 292, 365, 292.0f / 365.0f, -6.0f);
}

void check_unavailable_and_fixed()
{
    CalendarSettings settings;
    require(!read_calendar(settings, std::nullopt), "unknown day accepted");
    require(!read_calendar(settings, 0), "zero day accepted");
    require(!read_calendar(settings, -1), "negative day accepted");
    settings.first_season = static_cast<Season>(255);
    require(!read_calendar(settings, 1), "invalid first season accepted");
    settings.first_season = Season::summer;
    settings.season_days = {30, 30, 366, 30};
    require(!read_calendar(settings, 1), "invalid season duration accepted");
    settings.season_days = {0, 0, 0, 0};
    require(!read_calendar(settings, 1), "empty cycle accepted");
    settings.fixed_season = static_cast<Season>(255);
    require(!read_calendar(settings, 1), "invalid fixed season accepted");
    settings.fixed_season = Season::winter;
    const auto winter = read_calendar(settings, std::nullopt);
    require(winter && winter->season == Season::winter && winter->previous_season == Season::winter
            && !winter->day && winter->changeover == 1.0f && winter->temperature_shift_c == -24.0f,
            "fixed winter should apply with no day and no enabled cycle");
    settings.fixed_season = Season::summer;
    const auto summer = read_calendar(settings, 91);
    require(summer && summer->season == Season::summer && summer->previous_season == Season::summer
            && !summer->day && summer->changeover == 1.0f && summer->temperature_shift_c == 4.0f,
            "fixed season change should apply immediately");
}

}  // namespace

int main()
try {
    check_default_cycle();
    check_settings_edges();
    check_unavailable_and_fixed();
    std::cout << "Calendar verified across 480 default days, 10 settings boundaries and 9 fixed or unavailable cases\n";
}
catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
