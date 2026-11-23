#include "calendar_profile.hpp"

#include <cmath>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <string>

namespace {

pywel::CalendarProfileResult parse(const std::string& text)
{
    std::istringstream input(text);
    return pywel::read_calendar_profile(input);
}

void require(bool condition, const char* message)
{
    if (!condition) {
        throw std::runtime_error(message);
    }
}

void check_valid_profiles()
{
    const auto defaults = parse("[pywel-calendar-v1]");
    require(defaults.settings && !defaults.settings->fixed_season, "header should use calendar defaults");
    require(!pywel::read_calendar(*defaults.settings, std::nullopt), "unknown day should remain pending");
    const auto default_day = pywel::read_calendar(*defaults.settings, 31);
    require(default_day && default_day->season == pywel::Season::autumn && default_day->day
            && default_day->day->number == 1 && default_day->temperature_shift_c == 1.0f,
            "profile defaults should reach the model");
    const auto wind = parse("[pywel-calendar-v1]\nwind_everywhere=100\nwind_hernand=0\nwind_mountains=400\n");
    const auto index = [](pywel::WindRegion region) { return static_cast<std::size_t>(region); };
    require(wind.settings && wind.settings->wind_percent[index(pywel::WindRegion::everywhere)]==100u
            && wind.settings->wind_percent[index(pywel::WindRegion::hernand)]==0u
            && wind.settings->wind_percent[index(pywel::WindRegion::mountains)]==400u
            && !wind.settings->wind_percent[index(pywel::WindRegion::pailune)],"regional wind was not read");
    require(parse(pywel::serialize_calendar_profile(*wind.settings).value()).settings == wind.settings,
            "regional wind profiles did not round trip");
    require(!parse("[pywel-calendar-v1]\nwind_desert=401").settings
            && !parse("[pywel-calendar-v1]\nwind_hernand=20\nwind_hernand=0").settings,
            "invalid or duplicate wind accepted");

    const auto winter = parse("\xef\xbb\xbf# profile\r\n  [pywel-calendar-v1]\r\n"
                              " season = winter\r\n transition_days=4\r\n");
    require(winter.settings.has_value(), "BOM and CRLF profile refused");
    const auto fixed = pywel::read_calendar(*winter.settings, std::nullopt);
    require(fixed && fixed->season == pywel::Season::winter && !fixed->day
            && fixed->temperature_shift_c == -24.0f, "fixed winter should apply with unknown day");

    const auto rotating = parse("[pywel-calendar-v1]\nseason=calendar\nyear_start=winter\n"
                                "spring_days=0\nsummer_days=2\nautumn_days=0\nwinter_days=3\n"
                                "transition_days=5");
    require(rotating.settings.has_value(), "valid custom calendar refused");
    const auto custom = pywel::read_calendar(*rotating.settings, 4);
    require(custom && custom->season == pywel::Season::summer && custom->day && custom->day->number == 1
            && custom->previous_season == pywel::Season::winter && custom->changeover == 0.5f
            && std::abs(custom->temperature_shift_c + 10.0f) < 0.0001f,
            "custom durations and transition should reach the model");

    const auto fixed_empty = parse("[pywel-calendar-v1]\nseason=summer\nspring_days=0\n"
                                   "summer_days=0\nautumn_days=0\nwinter_days=0\n");
    require(fixed_empty.settings.has_value(), "a fixed season is valid without an enabled year");
    const auto fixed_summer = pywel::read_calendar(*fixed_empty.settings, 91);
    require(fixed_summer && fixed_summer->temperature_shift_c == 4.0f, "fixed mode should ignore the day");

    std::string at_limit = "[pywel-calendar-v1]\n#";
    at_limit.resize(pywel::calendar_profile_limit, 'a');
    require(parse(at_limit).settings.has_value(), "exact-size profile should pass");

    for (const std::string name : {"slow", "normal", "fast"}) {
        const auto profile = parse("[pywel-calendar-v1]\nsnow_pace=" + name);
        require(profile.settings.has_value(), "saved snow pace refused");
        const auto saved = pywel::serialize_calendar_profile(*profile.settings);
        require(saved && parse(*saved).settings == profile.settings, "snow pace failed to round-trip");
        if (name == "normal") require(saved == pywel::serialize_calendar_profile(*defaults.settings)
            && saved->find("snow_pace") == std::string::npos, "default profile format changed");
        else require(saved->find("snow_pace=" + name + "\n") != std::string::npos, "snow pace lost from export");
    }
    auto invalid = *defaults.settings;
    invalid.snow_pace = static_cast<pywel::SnowPace>(99);
    require(!pywel::serialize_calendar_profile(invalid), "invalid snow pace exported");
}

void check_refusals()
{
    struct Invalid {
        std::string text;
        std::string_view error;
        std::size_t line;
    };
    constexpr char header[] = "[pywel-calendar-v1]\n";
    const auto with = [&](std::string_view suffix) { return std::string(header) + std::string(suffix); };
    const Invalid cases[]{
        {with("snow_pace=immediate"), "unknown snow pace", 2},
        {with("snow_pace=slow\nsnow_pace=fast"), "duplicate calendar key", 3},
        {"", "expected [pywel-calendar-v1] header", 0},
        {"[Calendar]\nMode=day\n", "expected [pywel-calendar-v1] header", 1},
        {"[pywel-calendar-v2]", "expected [pywel-calendar-v1] header", 1},
        {with("winter_days 30"), "expected key=value", 2},
        {with("winter_day=30"), "unknown calendar key", 2},
        {with("season=winter\nseason=calendar"), "duplicate calendar key", 3},
        {with("year_start=calendar"), "unknown season", 2},
        {with("season=Winter"), "unknown season", 2},
        {with("transition_days="), "expected an unsigned day count", 2},
        {with("spring_days=-1"), "expected an unsigned day count", 2},
        {with("summer_days=3x"), "expected an unsigned day count", 2},
        {with("winter_days=10 # comment"), "expected an unsigned day count", 2},
        {with("transition_days=999999999999999"), "expected an unsigned day count", 2},
        {with("spring_days=366"), "season length must be between 0 and 365", 2},
        {with("spring_days=0\nsummer_days=0\nautumn_days=0\nwinter_days=0"),
         "day mode needs at least one enabled season", 0},
        {with(std::string_view("season=winter\0", 14)), "calendar profile contains a NUL byte", 0},
        {std::string(pywel::calendar_profile_limit + 1, 'a'), "calendar profile exceeds 4096 bytes", 0},
    };
    for (const auto& test : cases) {
        const auto result = parse(test.text);
        require(!result.settings && result.error == test.error && result.line == test.line,
                "profile error or line did not match");
    }
    std::istringstream failed_stream(header);
    failed_stream.setstate(std::ios::badbit);
    const auto error = pywel::read_calendar_profile(failed_stream);
    require(!error.settings && error.error == "could not read calendar profile", "bad stream accepted");
}

}  // namespace

int main()
try {
    check_valid_profiles();
    check_refusals();
    std::cout << "Verified calendar profiles, snow pace round-trips, invalid inputs and fixed/day selection\n";
}
catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
