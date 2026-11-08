#include "native_clock.hpp"

#include <limits>

namespace pywel {

std::optional<NativeClockReading> decode_native_clock(std::uint64_t ticks) noexcept
{
    constexpr std::uint64_t ticks_per_day = 75'600'000;
    const auto day = ticks / ticks_per_day;
    if (day == 0 || day > std::numeric_limits<std::uint32_t>::max()) {
        return std::nullopt;
    }

    // The native clock runs twice as fast during the first and last three displayed hours.
    constexpr std::uint64_t dawn = 5'400'000;
    constexpr std::uint64_t dusk = 70'200'000;
    const auto within_day = ticks % ticks_per_day;
    auto display_time = within_day + dawn;
    if (within_day < dawn) {
        display_time = within_day * 2;
    } else if (within_day >= dusk) {
        display_time = within_day * 2 - (dusk - dawn);
    }
    return NativeClockReading{static_cast<std::uint32_t>(day), static_cast<std::uint32_t>(display_time)};
}

}  // namespace pywel
