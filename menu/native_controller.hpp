#pragma once

#include "native_bytes.hpp"

#include <array>
#include <optional>

namespace pywel::menu {

struct AlmanacControllerIdentity {
    std::uint64_t producer;
    std::uint64_t generation;
    std::uint32_t user_index;
    bool operator==(const AlmanacControllerIdentity&) const = default;
};

struct NativeAlmanacControllerCopy {
    // Issued for the selected native producer's lifetime by the event source.
    std::uint64_t generation;
    CopiedNativeBytes producer;
};

struct NativeAlmanacControllerPoll {
    NativeAlmanacControllerCopy before;
    NativeAlmanacControllerCopy after;
    std::uint32_t call_rva;
    std::uint32_t return_rva;
    std::uint32_t user_argument;
    std::uint32_t result;
    std::uint64_t output_argument;
    CopiedNativeBytes output;
};

struct ObservedAlmanacControllerPoll {
    AlmanacControllerIdentity source;
    // Empty only for ERROR_DEVICE_NOT_CONNECTED. Other errors are refused.
    std::optional<std::array<std::uint8_t, 16>> state;
};

// Match the pinned device poll, not every XInput call in the process. The
// caller separately qualifies which producer belongs to the game's selected
// controller and protects its lifetime while collecting both copies.
std::optional<ObservedAlmanacControllerPoll> match_almanac_controller_poll(
    const AlmanacControllerIdentity& selected, const NativeAlmanacControllerPoll& poll) noexcept;

}  // namespace pywel::menu
