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

struct NativeFieldIdentity {
    std::uint64_t generation;
    std::uint16_t index;

    bool operator==(const NativeFieldIdentity&) const = default;
};

struct NativeFieldState {
    NativeFieldIdentity identity;
    std::uint8_t transition_phase;
};

struct NativeFieldCapture {
    NativeFieldState before;
    NativeFieldState after;
    // Recorded on the client's ordinary terminal edge, for this selection.
    std::optional<NativeFieldIdentity> normal_completion;
    // Copied only from the registered record branch of getCurrentFieldTime.
    std::span<const std::uint8_t> registered_time{};
};

bool is_qualified_native_field(const NativeFieldCapture& capture) noexcept;

// Takes a copied 2.04.08 world clock value whose owner has been qualified.
std::optional<NativeClockReading> decode_native_clock(std::uint64_t ticks) noexcept;

inline constexpr std::size_t native_field_time_bytes = 32;

// Decode a copied getCurrentFieldTime record. A structurally valid result
// alone does not establish a loaded field or distinguish a native fallback.
std::optional<NativeClockReading> decode_native_field_time(
    std::span<const std::uint8_t> record) noexcept;

}  // namespace pywel
