#include "calendar.hpp"
#include "native_clock.hpp"

#include <iostream>
#include <limits>
#include <stdexcept>

namespace {

void require(bool condition, const char* message)
{
    if (!condition) {
        throw std::runtime_error(message);
    }
}

void check_clock()
{
    struct Case {
        std::uint64_t ticks;
        std::uint32_t day;
        std::uint32_t milliseconds;
    };
    constexpr Case cases[]{
        {75'600'000, 1, 0},
        {80'999'999, 1, 10'799'998},
        {81'000'000, 1, 10'800'000},
        {81'000'001, 1, 10'800'001},
        {113'400'000, 1, 43'200'000},
        {145'799'999, 1, 75'599'999},
        {145'800'000, 1, 75'600'000},
        {145'800'001, 1, 75'600'002},
        {151'199'999, 1, 86'399'998},
        {151'200'000, 2, 0},
        {4'611'600'000, 61, 0},
        {6'917'400'000, 91, 43'200'000},
        {324'699'527'577'599'999, 4'294'967'295u, 86'399'998},
    };
    for (const auto& test : cases) {
        const auto result = pywel::decode_native_clock(test.ticks);
        require(result && result->day == test.day && result->millisecond_of_day == test.milliseconds,
                "native clock result differed");
    }
    for (const std::uint64_t invalid : {std::uint64_t{0}, std::uint64_t{75'599'999},
                                        std::uint64_t{324'699'527'577'600'000},
                                        std::numeric_limits<std::uint64_t>::max()}) {
        require(!pywel::decode_native_clock(invalid), "invalid native clock day accepted");
    }

    const auto winter = pywel::decode_native_clock(4'611'600'000);
    require(winter.has_value(), "valid winter clock refused");
    const auto reading = pywel::read_calendar(pywel::CalendarSettings{}, winter->day);
    require(reading && reading->season == pywel::Season::winter && reading->day
            && reading->day->number == 1 && reading->temperature_shift_c == -12.0f,
            "clock day did not reach the expected calendar changeover");
}

}  // namespace

int main()
try {
    check_clock();
    std::cout << "Verified 13 native clock values, 4 refusal cases and the calendar handoff\n";
}
catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
