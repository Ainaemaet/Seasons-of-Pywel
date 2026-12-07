#pragma once

#include "almanac_input.hpp"

#include <optional>

namespace pywel::menu {

// Windows Gaming Input fallback for controllers outside the XInput slots.
// Button positions match the existing XInput menu routing.
std::optional<std::uint16_t> read_almanac_windows_gamepad() noexcept;


// The qualified owner passes wButtons from one selected controller in order.
// Forward the returned wButtons with the original sticks and triggers. Notify
// disconnect before switching controllers. This adapter does not poll XInput.
class AlmanacGamepad {
public:
    AlmanacGamepad(AlmanacInput& input, std::uint64_t window) noexcept;
    std::uint16_t route(std::uint64_t window, std::uint16_t buttons) noexcept;
    void disconnect(std::uint64_t window) noexcept;
    std::size_t copy_held(std::span<AlmanacKey, 10> destination) const noexcept;

private:
    AlmanacInput& input_;
    std::uint64_t window_;
    std::uint16_t previous_ = 0;
    bool connected_ = false;
    bool opener_held_ = false;
};

}  // namespace pywel::menu
