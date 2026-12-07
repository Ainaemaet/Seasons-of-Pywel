#include "almanac_window_input.hpp"

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <Xinput.h>

#include <cstring>
#include <utility>

namespace pywel::menu {

AlmanacWindowInput::AlmanacWindowInput(std::uint64_t window) noexcept
    : window_(window), input_(window), keyboard_(input_, window), gamepad_(input_, window)
{}

void AlmanacWindowInput::set_renderer_ready(bool ready) noexcept
{
    const std::lock_guard lock{mutex_};
    if (!ready) shortcut_ = ShortcutState::waiting_for_release;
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

bool AlmanacWindowInput::pointer(
    std::uint64_t window, float x, float y, int button, bool down, float wheel) noexcept
{
    const std::lock_guard lock{mutex_};
    return input_.pointer(window, x, y, button, down, wheel);
}

bool AlmanacWindowInput::text(std::uint64_t window, char32_t character) noexcept
{
    const std::lock_guard lock{mutex_};
    if (character >= U'0' && character <= U'9') {
        return input_.text(window, static_cast<AlmanacKey>(
            static_cast<unsigned>(AlmanacKey::zero) + character - U'0'), character);
    }
    switch (character) {
    case U'.': return input_.text(window, AlmanacKey::decimal, character);
    case U'-': return input_.text(window, AlmanacKey::minus, character);
    case U'+': return input_.text(window, AlmanacKey::plus, character);
    default: return false;
    }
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
        if (*game_controller_user_ != user) {
            return buttons;
        }
        const auto forwarded = gamepad_.route(window, buttons);
        captured_game_buttons_ = static_cast<std::uint16_t>(buttons & ~forwarded);
        return forwarded;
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
        captured_game_buttons_ = static_cast<std::uint16_t>(buttons & ~forwarded);
    } else {
        gamepad_.disconnect(window);
    }
    return forwarded;
}

void AlmanacWindowInput::filter_game_controller(
    std::uint64_t window, std::uint32_t user, XINPUT_STATE& state, bool foreground) noexcept
{
    const std::lock_guard lock{mutex_};
    if (!window || window != window_ || user >= game_packets_.size()) {
        return;
    }

    const auto raw = state.Gamepad;
    if (foreground && input_.visible()) {
        state.Gamepad = {};
    } else if (foreground && game_controller_user_ == user) {
        state.Gamepad.wButtons = static_cast<std::uint16_t>(raw.wButtons & ~captured_game_buttons_);
    }

    // The game skips updates when the packet number is unchanged. The book
    // can change the forwarded controls without a new hardware packet.
    auto& packet = game_packets_[user];
    static_assert(sizeof(state.Gamepad) == sizeof(packet.controls));
    if (packet.renumbered) {
        if (std::memcmp(packet.controls.data(), &state.Gamepad, sizeof(state.Gamepad)) != 0) {
            ++packet.number;
        }
    } else {
        packet.renumbered = std::memcmp(&raw, &state.Gamepad, sizeof(raw)) != 0;
        packet.number = state.dwPacketNumber + (packet.renumbered ? 1u : 0u);
    }
    std::memcpy(packet.controls.data(), &state.Gamepad, sizeof(state.Gamepad));
    state.dwPacketNumber = packet.number;
}

void AlmanacWindowInput::game_controller_disconnected(std::uint64_t window, std::uint32_t user) noexcept
{
    const std::lock_guard lock{mutex_};
    if (window == window_ && user < game_packets_.size()) {
        game_packets_[user] = {};
    }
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
        captured_game_buttons_ = 0;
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

bool AlmanacWindowInput::pointer_capture_pending() const noexcept
{
    const std::lock_guard lock{mutex_};
    return input_.pointer_capture_pending();
}

bool AlmanacWindowInput::set_keyboard_idle_focus(std::uint64_t window, bool focused) noexcept
{
    const std::lock_guard lock{mutex_};
    std::array<AlmanacKey, 10> held{};
    const auto count = gamepad_.copy_held(held);
    return keyboard_.focus(window, focused, {}, {held.data(), count});
}

AlmanacShortcutEvent AlmanacWindowInput::sample_keyboard_shortcut(std::uint64_t window, bool foreground,
                                                                 bool letter_down, bool modifiers, bool alt_down) noexcept
{
    const std::lock_guard lock{mutex_};
    using State = ShortcutState;
    using Event = AlmanacShortcutEvent;
    if (!window || window != window_) return Event::none;
    if (!foreground || !input_.renderer_ready()) {
        shortcut_ = State::waiting_for_release;
        keyboard_.focus(window, false);
        return Event::none;
    }
    if (alt_down) {
        shortcut_ = State::waiting_for_release;
        return Event::none;
    }
    if (letter_down) {
        if (shortcut_ == State::armed) {
            shortcut_ = modifiers ? State::pressed : State::waiting_for_release;
            if (modifiers) return Event::pressed;
        }
        return Event::none;
    }

    // Leave releases belonging to an existing menu press on the window route.
    // The neutral shortcut sample lets the controller use the same focus state.
    if (!input_.keyboard_capture_pending()) {
        std::array<AlmanacKey, 10> held{};
        const auto count = gamepad_.copy_held(held);
        keyboard_.focus(window, true, {}, {held.data(), count});
    }
    const auto previous = std::exchange(shortcut_, State::armed);
    if (previous == State::pressed) {
        const bool opening = !input_.visible();
        if (input_.set_open(window, opening)) return opening ? Event::opened : Event::closed;
    }
    return previous == State::waiting_for_release ? Event::armed : Event::none;
}

AlmanacInputFrame AlmanacWindowInput::take_frame() noexcept
{
    const std::lock_guard lock{mutex_};
    return input_.take_frame();
}

void AlmanacWindowInput::close() noexcept
{
    const std::lock_guard lock{mutex_};
    input_.set_open(window_, false);
}

#ifndef PYWEL_ALMANAC_DIRECT2D
bool AlmanacWindowInput::apply(ImGuiIO& io) noexcept
{
    const std::lock_guard lock{mutex_};
    return input_.apply(io);
}
#endif

}  // namespace pywel::menu
