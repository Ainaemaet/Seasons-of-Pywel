#pragma once

#include <cstdint>
#include <optional>

namespace pywel {

struct NativeClockReading {
    std::uint32_t day;
    std::uint32_t millisecond_of_day;
};

// Takes a copied 2.04.08 world clock value whose owner has been qualified.
std::optional<NativeClockReading> decode_native_clock(std::uint64_t ticks) noexcept;

}  // namespace pywel
