#include "almanac_window_input.hpp"

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <Xinput.h>

namespace pywel::menu {

AlmanacWindowInput::AlmanacWindowInput(std::uint64_t window) noexcept
    : window_(window), input_(window), keyboard_(input_, window), gamepad_(input_, window)
{}

void AlmanacWindowInput::set_renderer_ready(bool ready) noexcept
{
    const std::lock_guard lock{mutex_};
    input_.set_renderer_ready(ready);
}

bool AlmanacWindowInput::set_open(std::uint64_t window, bool open) noexcept
{
    const std::lock_guard lock{mutex_};
    return input_.set_open(window, open);
}

bool AlmanacWindowInput::set_focus(std::uint64_t window, bool focused,
                                  std::span<const AlmanacKeyboardEvent> held,
                                  std::span<const AlmanacKey> pad_held) noexcept
{
    const std::lock_guard lock{mutex_};
    return keyboard_.focus(window, focused, held, pad_held);
}

bool AlmanacWindowInput::keyboard(std::uint64_t window, const AlmanacKeyboardEvent& event) noexcept
{
    const std::lock_guard lock{mutex_};
    return keyboard_.route(window, event);
}

std::uint16_t AlmanacWindowInput::controller(std::uint64_t window, std::uint16_t buttons) noexcept
{
    const std::lock_guard lock{mutex_};
    return gamepad_.route(window, buttons);
}

void AlmanacWindowInput::disconnect_controller(std::uint64_t window) noexcept
{
    const std::lock_guard lock{mutex_};
    gamepad_.disconnect(window);
}

std::uint16_t AlmanacWindowInput::game_controller(
    std::uint64_t window, std::uint32_t user, std::uint16_t buttons) noexcept
{
    const std::lock_guard lock{mutex_};
    if (!window || window != window_ || user >= game_controller_buttons_.size() || !input_.renderer_ready()) {
        return buttons;
    }
    const auto previous = game_controller_buttons_[user];
    game_controller_buttons_[user] = buttons;
    if (game_controller_user_) {
        return *game_controller_user_ == user ? gamepad_.route(window, buttons) : buttons;
    }

    // The controller issuing the first deliberate opener becomes the menu
    // controller. Other game-polled slots keep their original packets.
    const bool opener = (previous & buttons & XINPUT_GAMEPAD_LEFT_SHOULDER)
        && !(previous & XINPUT_GAMEPAD_BACK) && (buttons & XINPUT_GAMEPAD_BACK);
    if (!opener) {
        return buttons;
    }
    gamepad_.route(window, previous);
    const auto forwarded = gamepad_.route(window, buttons);
    if (forwarded != buttons) {
        game_controller_user_ = user;
    } else {
        gamepad_.disconnect(window);
    }
    return forwarded;
}

void AlmanacWindowInput::game_controller_lost(
    std::uint64_t window, std::optional<std::uint32_t> user) noexcept
{
    const std::lock_guard lock{mutex_};
    if (!window || window != window_ || (user && *user >= game_controller_buttons_.size())) {
        return;
    }
    if (user) {
        game_controller_buttons_[*user] = 0;
    } else {
        game_controller_buttons_ = {};
    }
    if (game_controller_user_ && (!user || user == game_controller_user_)) {
        gamepad_.disconnect(window);
        game_controller_user_.reset();
    }
}

bool AlmanacWindowInput::set_controller_source(
    std::uint64_t window, std::optional<AlmanacControllerIdentity> source) noexcept
{
    const std::lock_guard lock{mutex_};
    if (window == 0 || window != window_ || (source && (source->producer == 0
        || source->generation == 0 || source->user_index >= 4))) {
        return false;
    }
    if (controller_source_ != source) {
        gamepad_.disconnect(window);
        controller_source_ = source;
    }
    return true;
}

std::optional<ObservedAlmanacControllerPoll> AlmanacWindowInput::controller_poll(
    std::uint64_t window, const NativeAlmanacControllerPoll& poll) noexcept
{
    const std::lock_guard lock{mutex_};
    if (window == 0 || window != window_ || !controller_source_) {
        return std::nullopt;
    }
    auto sample = match_almanac_controller_poll(*controller_source_, poll);
    if (!sample) {
        return std::nullopt;
    }
    if (sample->state) {
        const auto buttons = native_bytes::value_at<std::uint16_t>(*sample->state, 4);
        const auto forwarded = gamepad_.route(window, buttons);
        std::memcpy(sample->state->data() + 4, &forwarded, sizeof(forwarded));
    } else {
        gamepad_.disconnect(window);
    }
    return sample;
}

bool AlmanacWindowInput::visible() const noexcept
{
    const std::lock_guard lock{mutex_};
    return input_.visible();
}

bool AlmanacWindowInput::renderer_ready() const noexcept
{
    const std::lock_guard lock{mutex_};
    return input_.renderer_ready();
}

bool AlmanacWindowInput::keyboard_capture_pending() const noexcept
{
    const std::lock_guard lock{mutex_};
    return input_.keyboard_capture_pending();
}

bool AlmanacWindowInput::set_keyboard_idle_focus(std::uint64_t window, bool focused) noexcept
{
    const std::lock_guard lock{mutex_};
    std::array<AlmanacKey, 10> held{};
    const auto count = gamepad_.copy_held(held);
    return keyboard_.focus(window, focused, {}, {held.data(), count});
}

bool AlmanacWindowInput::apply(ImGuiIO& io) noexcept
{
    const std::lock_guard lock{mutex_};
    return input_.apply(io);
}

}  // namespace pywel::menu
