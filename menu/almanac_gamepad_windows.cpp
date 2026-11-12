#include "almanac_gamepad_windows.hpp"

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <Xinput.h>

namespace pywel::menu {
namespace {

struct Button {
    std::uint16_t bit;
    AlmanacKey key;
};

constexpr Button pad_keys[]{
    {XINPUT_GAMEPAD_DPAD_UP, AlmanacKey::pad_up},
    {XINPUT_GAMEPAD_DPAD_DOWN, AlmanacKey::pad_down},
    {XINPUT_GAMEPAD_DPAD_LEFT, AlmanacKey::pad_left},
    {XINPUT_GAMEPAD_DPAD_RIGHT, AlmanacKey::pad_right},
    {XINPUT_GAMEPAD_A, AlmanacKey::pad_accept},
    {XINPUT_GAMEPAD_B, AlmanacKey::pad_cancel},
    {XINPUT_GAMEPAD_X, AlmanacKey::pad_left_face},
    {XINPUT_GAMEPAD_Y, AlmanacKey::pad_top_face},
    {XINPUT_GAMEPAD_LEFT_SHOULDER, AlmanacKey::pad_left_shoulder},
    {XINPUT_GAMEPAD_RIGHT_SHOULDER, AlmanacKey::pad_right_shoulder},
};

}  // namespace

AlmanacGamepad::AlmanacGamepad(AlmanacInput& input, std::uint64_t window) noexcept
    : input_(input), window_(window)
{}

std::uint16_t AlmanacGamepad::route(std::uint64_t window, std::uint16_t buttons) noexcept
{
    if (window == 0 || window != window_) {
        return buttons;
    }
    if (!connected_) {
        std::array<AlmanacKey, std::size(pad_keys)> held{};
        std::size_t count = 0;
        for (const auto& button : pad_keys) {
            if (buttons & button.bit) {
                held[count++] = button.key;
            }
        }
        connected_ = input_.set_controller(window, true, {held.data(), count});
        previous_ = connected_ ? buttons : 0;
        return buttons;
    }

    const bool back_down = (buttons & XINPUT_GAMEPAD_BACK) != 0;
    const bool opening = back_down && !(previous_ & XINPUT_GAMEPAD_BACK)
        && (buttons & previous_ & XINPUT_GAMEPAD_LEFT_SHOULDER);
    auto game_buttons = buttons;
    for (const auto& button : pad_keys) {
        const bool down = (buttons & button.bit) != 0;
        const bool was_down = (previous_ & button.bit) != 0;
        if ((down || was_down) && input_.key(window, button.key, down)) {
            game_buttons = static_cast<std::uint16_t>(game_buttons & ~button.bit);
        }
    }
    if (opening) {
        opener_held_ = input_.set_open(window, !input_.visible());
    }
    if (opener_held_) {
        game_buttons = static_cast<std::uint16_t>(game_buttons & ~XINPUT_GAMEPAD_BACK);
        opener_held_ = back_down;
    }
    previous_ = buttons;
    return game_buttons;
}

void AlmanacGamepad::disconnect(std::uint64_t window) noexcept
{
    if (connected_ && window == window_ && input_.set_controller(window, false)) {
        previous_ = 0;
        connected_ = false;
        opener_held_ = false;
    }
}

std::size_t AlmanacGamepad::copy_held(std::span<AlmanacKey, 10> destination) const noexcept
{
    static_assert(std::size(pad_keys) == 10);
    std::size_t count = 0;
    for (const auto& button : pad_keys) {
        if (connected_ && (previous_ & button.bit)) {
            destination[count++] = button.key;
        }
    }
    return count;
}

}  // namespace pywel::menu
