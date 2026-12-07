#include "calendar.hpp"

#include <algorithm>
#include <cmath>

namespace pywel {
namespace {

constexpr std::array<float, 4> seasonal_shift_c{-6.0f, summer_temperature_shift_c, -8.0f, winter_temperature_shift_c};
constexpr std::size_t season_count = seasonal_shift_c.size();

}  // namespace

std::optional<SeasonReading> read_calendar(
    const CalendarSettings& settings, std::optional<std::int64_t> game_day) noexcept
{
    if (settings.fixed_season) {
        const auto season = *settings.fixed_season;
        const auto index = static_cast<std::size_t>(season);
        if (index >= season_count) {
            return std::nullopt;
        }
        return SeasonReading{season, season, std::nullopt, 1.0f, seasonal_shift_c[index]};
    }

    const auto first = static_cast<std::size_t>(settings.first_season);
    if (!game_day || *game_day < 1 || first >= season_count) {
        return std::nullopt;
    }

    std::array<std::size_t, season_count> active{};
    std::size_t active_count = 0;
    unsigned year_days = 0;
    for (std::size_t step = 0; step < season_count; ++step) {
        const auto index = (first + step) % season_count;
        const auto length = settings.season_days[index];
        if (length > max_calendar_season_days) {
            return std::nullopt;
        }
        if (length != 0) {
            active[active_count++] = index;
            year_days += length;
        }
    }
    if (year_days == 0) {
        return std::nullopt;
    }

    auto day = static_cast<unsigned>(static_cast<std::uint64_t>(*game_day - 1) % year_days) + 1;
    for (std::size_t position = 0; position < active_count; ++position) {
        const auto current = active[position];
        const auto length = settings.season_days[current];
        if (day > length) {
            day -= length;
            continue;
        }

        const auto previous = active[(position + active_count - 1) % active_count];
        const auto transition_days = std::min(settings.changeover_days, length);
        const float weight = transition_days == 0 ? 1.0f
            : static_cast<float>(std::min(day, transition_days)) / static_cast<float>(transition_days);
        const float shift = std::lerp(seasonal_shift_c[previous], seasonal_shift_c[current], weight);
        return SeasonReading{static_cast<Season>(current), static_cast<Season>(previous),
                             SeasonDay{day, length, transition_days}, weight, shift};
    }
    return std::nullopt;
}

}  // namespace pywel
