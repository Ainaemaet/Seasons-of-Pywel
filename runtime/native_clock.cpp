#include "native_clock.hpp"

#include <array>
#include <bit>
#include <cstring>
#include <limits>

namespace pywel {

bool is_qualified_native_field(const NativeFieldCapture& capture) noexcept
{
    constexpr std::uint8_t terminal_phase = 0x18;
    constexpr std::uint16_t unselected_index = 0xffff;
    const auto& before = capture.before;
    const auto& after = capture.after;
    return before.transition_phase == terminal_phase && after.transition_phase == terminal_phase
        && before.identity.generation != 0 && before.identity.index != unselected_index
        && before.identity == after.identity && capture.normal_completion == before.identity;
}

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

std::optional<NativeClockReading> decode_native_field_time(
    std::span<const std::uint8_t> record) noexcept
{
    if (record.size() != native_field_time_bytes) {
        return std::nullopt;
    }

    static_assert(std::endian::native == std::endian::little);
    std::array<std::uint32_t, 5> values{};
    std::memcpy(values.data(), record.data(), values.size() * sizeof(values[0]));
    const auto [day, hour, minute, second, millisecond] = values;
    if (day == 0 || hour >= 24 || minute >= 60 || second >= 60 || millisecond >= 1000) {
        return std::nullopt;
    }
    return NativeClockReading{day, ((hour * 60 + minute) * 60 + second) * 1000 + millisecond};
}

}  // namespace pywel
