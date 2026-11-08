#include "calendar.hpp"
#include "native_clock.hpp"

#include <array>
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

void check_field_time()
{
    std::array<std::uint8_t, pywel::native_field_time_bytes> field{};
    field[0] = 1;
    field[4] = 12;
    field[22] = 12;
    const auto noon = pywel::decode_native_field_time(field);
    require(noon && noon->day == 1 && noon->millisecond_of_day == 43'200'000,
            "wrong day-one noon record");

    field[0] = 0x34;
    field[1] = 0x12;
    field[4] = 23;
    field[8] = 59;
    field[12] = 59;
    field[16] = 0xe7;
    field[17] = 0x03;
    const auto last = pywel::decode_native_field_time(field);
    require(last && last->day == 0x1234 && last->millisecond_of_day == 86'399'999,
            "wrong little-endian day or end-of-day record");
    require(!pywel::decode_native_field_time(std::span{field}.first(31)), "short record accepted");
    std::array<std::uint8_t, 33> oversized{};
    oversized[0] = 1;
    require(!pywel::decode_native_field_time(oversized), "oversized record accepted");

    const std::size_t offsets[]{0, 4, 8, 12, 16};
    for (const auto offset : offsets) {
        auto invalid = field;
        if (offset == 0) {
            invalid[0] = 0;
            invalid[1] = 0;
        } else {
            ++invalid[offset];
        }
        require(!pywel::decode_native_field_time(invalid), "out-of-range FieldTime accepted");
    }
}

}  // namespace

int main()
try {
    check_clock();
    check_field_time();
    std::cout << "Verified 18 native tick checks and 9 copied FieldTime checks\n";
}
catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
