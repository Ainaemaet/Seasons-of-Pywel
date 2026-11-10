#pragma once

#include "almanac_input.hpp"

#include <optional>

namespace pywel::menu {

struct AlmanacKeyboardEvent {
    std::optional<AlmanacKey> key;
    std::uint16_t scan;  // Includes the extended-key flag in bit 8.
    bool down;
    bool repeat;
};

// Decode a copied ordinary Windows key message. The producer tracks held
// physical keys by scan before routing to AlmanacInput. For a release, use
// the key from the original press, since the current virtual key may differ.
// A character message needs separate originating-press evidence.
std::optional<AlmanacKeyboardEvent> decode_almanac_key_message(
    std::uint32_t message, std::uintptr_t virtual_key, std::uint32_t flags) noexcept;

}  // namespace pywel::menu
