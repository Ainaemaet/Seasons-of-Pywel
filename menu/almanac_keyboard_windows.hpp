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

// Called serially by the qualified window input owner. Physical aliases of
// a normalized key share its first press owner until all aliases are released.
// Forward every focus change through this adapter.
class AlmanacKeyboard {
public:
    AlmanacKeyboard(AlmanacInput& input, std::uint64_t window) noexcept;
    bool route(std::uint64_t window, const AlmanacKeyboardEvent& event) noexcept;
    // On focus gain, held and pad_held must be complete current snapshots.
    bool focus(std::uint64_t window, bool focused,
               std::span<const AlmanacKeyboardEvent> held = {},
               std::span<const AlmanacKey> pad_held = {}) noexcept;

private:
    struct Press {
        std::optional<AlmanacKey> key;
        bool owned = false;
    };
    static constexpr auto key_count = static_cast<std::size_t>(AlmanacKey::pad_up);
    static constexpr std::size_t scan_count = 512;
    AlmanacInput& input_;
    std::uint64_t window_;
    std::array<Press, scan_count> presses_{};
    std::array<std::uint16_t, key_count> counts_{};
    bool focused_ = false;
};

}  // namespace pywel::menu
