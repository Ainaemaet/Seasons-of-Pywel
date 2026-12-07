#pragma once

#include "almanac_gamepad_windows.hpp"
#include "almanac_keyboard_windows.hpp"
#include "native_controller.hpp"

#include <mutex>

struct _XINPUT_STATE;

namespace pywel::menu {

enum class AlmanacShortcutEvent { none, armed, pressed, opened, closed };

// One state for the owned game window. Input callbacks and the render thread
// serialize only input state and the transfer into ImGui. No draw, file or
// native callback runs while the input mutex is held.
class AlmanacWindowInput {
public:
    static constexpr std::uint32_t windows_gamepad_slot = 4;
    explicit AlmanacWindowInput(std::uint64_t window) noexcept;
    void set_renderer_ready(bool ready) noexcept;
    bool set_open(std::uint64_t window, bool open) noexcept;
    bool set_focus(std::uint64_t window, bool focused,
                   std::span<const AlmanacKeyboardEvent> held = {},
                   std::span<const AlmanacKey> pad_held = {}) noexcept;
    bool keyboard(std::uint64_t window, const AlmanacKeyboardEvent& event) noexcept;
    std::uint16_t controller(std::uint64_t window, std::uint16_t buttons) noexcept;
    void disconnect_controller(std::uint64_t window) noexcept;
    bool pointer(std::uint64_t window, float x, float y, int button, bool down, float wheel) noexcept;
    bool text(std::uint64_t window, char32_t character) noexcept;
    std::uint16_t game_controller(std::uint64_t window, std::uint32_t user, std::uint16_t buttons) noexcept;
    void filter_game_controller(std::uint64_t window, std::uint32_t user,
                                _XINPUT_STATE& state, bool foreground) noexcept;
    void game_controller_disconnected(std::uint64_t window, std::uint32_t user) noexcept;
    void game_controller_lost(std::uint64_t window, std::optional<std::uint32_t> user = std::nullopt) noexcept;
    bool set_controller_source(std::uint64_t window, std::optional<AlmanacControllerIdentity> source) noexcept;
    std::optional<ObservedAlmanacControllerPoll> controller_poll(
        std::uint64_t window, const NativeAlmanacControllerPoll& poll) noexcept;
    bool visible() const noexcept;
    std::uint64_t window() const noexcept { return window_; }
    bool renderer_ready() const noexcept;
    bool keyboard_capture_pending() const noexcept;
    bool pointer_capture_pending() const noexcept;
    // The window source must first observe that every keyboard key is up.
    bool set_keyboard_idle_focus(std::uint64_t window, bool focused) noexcept;
    AlmanacShortcutEvent sample_keyboard_shortcut(std::uint64_t window, bool foreground,
                                                  bool letter_down, bool modifiers, bool alt_down) noexcept;
    bool apply(ImGuiIO& io) noexcept;
    AlmanacInputFrame take_frame() noexcept;
    void close() noexcept;

private:
    const std::uint64_t window_;
    mutable std::mutex mutex_;
    AlmanacInput input_;
    AlmanacKeyboard keyboard_;
    AlmanacGamepad gamepad_;
    enum class ShortcutState { waiting_for_release, armed, pressed };
    ShortcutState shortcut_ = ShortcutState::waiting_for_release;
    std::optional<AlmanacControllerIdentity> controller_source_;
    std::array<std::uint16_t, windows_gamepad_slot + 1> game_controller_buttons_{};
    std::optional<std::uint32_t> game_controller_user_;
    std::uint16_t captured_game_buttons_ = 0;
    struct GamePacket {
        std::array<std::byte, 12> controls{};
        std::uint32_t number = 0;
        bool renumbered = false;
    };
    std::array<GamePacket, windows_gamepad_slot> game_packets_{};
};

}  // namespace pywel::menu
