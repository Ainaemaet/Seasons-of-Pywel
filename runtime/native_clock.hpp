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

struct ClientFieldSelection {
    std::uint64_t owner;
    NativeFieldIdentity identity;

    bool operator==(const ClientFieldSelection&) const = default;
};

struct CopiedClientFieldPhase {
    ClientFieldSelection selection;
    std::uint8_t phase;
};

struct CopiedClientFieldTime {
    ClientFieldSelection selection;
    std::uint32_t write_rva;
    std::span<const std::uint8_t> record;
};

// One collector per session. The adapter serializes the pinned write events
// and binds callbacks to the selection when their native work starts.
class ClientFieldCollector {
public:
    ClientFieldCollector() = default;
    ClientFieldCollector(const ClientFieldCollector&) = delete;
    ClientFieldCollector& operator=(const ClientFieldCollector&) = delete;

    std::optional<ClientFieldSelection> observe_selection(
        std::uint32_t write_rva, std::uint64_t owner, std::uint16_t index) noexcept;
    void observe_clear(std::uint32_t write_rva, const ClientFieldSelection& selection) noexcept;
    bool observe_completion(std::uint32_t write_rva, const ClientFieldSelection& selection,
                            std::uint8_t before, std::uint8_t after) noexcept;
    // Observe a current phase in native order, not a queued snapshot. A field
    // leaving terminal phase needs a new selection before another admission.
    void observe_phase(const CopiedClientFieldPhase& current) noexcept;
    bool is_current(const NativeFieldIdentity& field) const noexcept;

    // The returned time view borrows the caller-owned clock record.
    std::optional<NativeFieldCapture> capture(
        const CopiedClientFieldPhase& before, const CopiedClientFieldPhase& after,
        const std::optional<CopiedClientFieldTime>& clock = {}) const noexcept;

private:
    std::optional<ClientFieldSelection> selection_;
    std::uint64_t generation_ = 0;
    bool complete_ = false;
};

// Takes a copied 2.04.08 world clock value whose owner has been qualified.
std::optional<NativeClockReading> decode_native_clock(std::uint64_t ticks) noexcept;

inline constexpr std::size_t native_field_time_bytes = 32;

// Decode a copied getCurrentFieldTime record. A structurally valid result
// alone does not establish a loaded field or distinguish a native fallback.
std::optional<NativeClockReading> decode_native_field_time(
    std::span<const std::uint8_t> record) noexcept;

}  // namespace pywel
