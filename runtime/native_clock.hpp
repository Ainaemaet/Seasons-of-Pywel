#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>

namespace pywel {

struct NativeClockReading {
    std::uint32_t day;
    std::uint32_t millisecond_of_day;
};

// Takes a copied 2.04.08 world clock value whose owner has been qualified.
std::optional<NativeClockReading> decode_native_clock(std::uint64_t ticks) noexcept;

inline constexpr std::size_t native_field_time_bytes = 32;

// Decode a copied getCurrentFieldTime record. A structurally valid result
// alone does not establish a loaded field or distinguish a native fallback.
std::optional<NativeClockReading> decode_native_field_time(
    std::span<const std::uint8_t> record) noexcept;

}  // namespace pywel
