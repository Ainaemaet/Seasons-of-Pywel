#include "almanac_input.hpp"

#ifndef PYWEL_ALMANAC_DIRECT2D
#include <imgui.h>
#endif

#include <algorithm>
#include <utility>

namespace pywel::menu {
#ifndef PYWEL_ALMANAC_DIRECT2D
namespace {

constexpr std::array key_map{
    ImGuiKey_Tab, ImGuiKey_LeftArrow, ImGuiKey_RightArrow, ImGuiKey_UpArrow, ImGuiKey_DownArrow,
    ImGuiKey_PageUp, ImGuiKey_PageDown, ImGuiKey_Home, ImGuiKey_End, ImGuiKey_Backspace, ImGuiKey_Delete,
    ImGuiKey_Enter, ImGuiKey_Escape, ImGuiKey_Space, ImGuiMod_Shift, ImGuiMod_Ctrl,
    ImGuiKey_A, ImGuiKey_C, ImGuiKey_V, ImGuiKey_X, ImGuiKey_Y, ImGuiKey_Z,
    ImGuiKey_0, ImGuiKey_1, ImGuiKey_2, ImGuiKey_3, ImGuiKey_4, ImGuiKey_5, ImGuiKey_6, ImGuiKey_7,
    ImGuiKey_8, ImGuiKey_9, ImGuiKey_Minus, ImGuiKey_Equal, ImGuiKey_Period,
    ImGuiKey_GamepadDpadUp, ImGuiKey_GamepadDpadDown, ImGuiKey_GamepadDpadLeft, ImGuiKey_GamepadDpadRight,
    ImGuiKey_GamepadFaceDown, ImGuiKey_GamepadFaceRight, ImGuiKey_GamepadFaceLeft, ImGuiKey_GamepadFaceUp,
    ImGuiKey_GamepadL1, ImGuiKey_GamepadR1,
};
static_assert(key_map.size() == static_cast<std::size_t>(AlmanacKey::count));

}  // namespace
#endif

AlmanacInput::AlmanacInput(std::uint64_t window) noexcept : window_(window) {}

bool AlmanacInput::matches(std::uint64_t window) const noexcept
{
    return window_ != 0 && window == window_;
}

bool AlmanacInput::visible() const noexcept
{
    return ready_ && focused_ && open_;
}

bool AlmanacInput::renderer_ready() const noexcept
{
    return ready_;
}

bool AlmanacInput::keyboard_capture_pending() const noexcept
{
    return std::find(routes_.begin(), routes_.begin() + first_pad, Route::menu) != routes_.begin() + first_pad;
}

bool AlmanacInput::pointer_capture_pending() const noexcept
{
    return std::ranges::find(pointer_buttons_, Route::menu) != pointer_buttons_.end();
}

void AlmanacInput::reset_ui() noexcept
{
    event_count_ = 0;
    pointer_count_ = 0;
    next_order_ = 0;
    overflow_ = false;
    reset_ = true;
    focus_menu_ = visible();
}

void AlmanacInput::set_renderer_ready(bool ready) noexcept
{
    if (ready_ == ready) {
        return;
    }
    ready_ = ready;
    if (!ready_) {
        open_ = false;
    }
    reset_ui();
}

bool AlmanacInput::set_open(std::uint64_t window, bool open) noexcept
{
    if (!matches(window) || (open && (!ready_ || !focused_))) {
        return false;
    }
    if (open_ != open) {
        open_ = open;
        reset_ui();
    }
    return true;
}

bool AlmanacInput::reconcile(std::span<const AlmanacKey> held, std::size_t first) noexcept
{
    std::array<bool, keys> down{};
    for (const auto key : held) {
        const auto index = static_cast<std::size_t>(key);
        if (index < first || index >= keys || (index >= first_pad && !controller_)) {
            return false;
        }
        down[index] = true;
    }
    for (auto index = first; index < keys; ++index) {
        if (!down[index]) {
            routes_[index] = Route::up;
        } else if (routes_[index] == Route::up) {
            // A press that happened away from the menu already belongs to the game.
            routes_[index] = Route::game;
        }
    }
    return true;
}

bool AlmanacInput::set_focus(std::uint64_t window, bool focused, std::span<const AlmanacKey> held) noexcept
{
    if (!matches(window)) {
        return false;
    }
    if (focused_ != focused) {
        if (focused && !reconcile(held, 0)) {
            return false;
        }
        focused_ = focused;
        if (!focused) {
            pointer_buttons_ = {};
        }
        reset_ui();
    }
    return true;
}

bool AlmanacInput::set_controller(std::uint64_t window, bool connected, std::span<const AlmanacKey> held) noexcept
{
    if (!matches(window)) {
        return false;
    }
    if (controller_ != connected) {
        controller_ = connected;
        if (!reconcile(connected ? held : std::span<const AlmanacKey>{}, first_pad)) {
            controller_ = false;
            return false;
        }
        reset_ui();
    }
    return true;
}

void AlmanacInput::enqueue(Event event) noexcept
{
    if (event_count_ == events_.size()) {
        // Discard a partial input sequence. Keep game/menu ownership for releases.
        reset_ui();
        overflow_ = true;
    }
    if (!overflow_) {
        event.order = next_order_++;
        events_[event_count_++] = event;
    }
}

bool AlmanacInput::key(std::uint64_t window, AlmanacKey key_value, bool down) noexcept
{
    const auto index = static_cast<std::size_t>(key_value);
    if (!matches(window) || index >= keys || (index >= first_pad && !controller_)) {
        return false;
    }
    auto& route = routes_[index];
    if (down && route == Route::up) {
        route = visible() ? Route::menu : Route::game;
        if (route == Route::menu) {
            enqueue({key_value, true, 0});
        }
    } else if (!down) {
        const bool owned = std::exchange(route, Route::up) == Route::menu;
        if (owned && visible()) {
            enqueue({key_value, false, 0});
        }
        return owned;
    }
    return route == Route::menu;
}

bool AlmanacInput::text(std::uint64_t window, AlmanacKey source, char32_t character) noexcept
{
    const auto index = static_cast<std::size_t>(source);
    if (!matches(window) || index >= first_pad || routes_[index] != Route::menu) {
        return false;
    }
    if (visible() && character >= U' ' && character <= 0x10ffff
        && !(character >= 0xd800 && character <= 0xdfff)) {
        enqueue({source, false, character});
    }
    return true;
}

bool AlmanacInput::pointer(std::uint64_t window, float x, float y, int button, bool down, float wheel) noexcept
{
    if (!matches(window) || button >= static_cast<int>(pointer_buttons_.size())) {
        return false;
    }
    bool consumed = visible();
    if (button >= 0) {
        auto& owner = pointer_buttons_[static_cast<std::size_t>(button)];
        if (down && owner == Route::up) {
            owner = consumed ? Route::menu : Route::game;
        }
        consumed = (down ? owner : std::exchange(owner, Route::up)) == Route::menu;
    }
    if (consumed && visible()) {
        const PointerEvent event{x, y, wheel, button, down, next_order_++};
        if (button < 0 && wheel == 0 && pointer_count_ && pointer_events_[pointer_count_ - 1].button < 0
            && pointer_events_[pointer_count_ - 1].wheel == 0
            && pointer_events_[pointer_count_ - 1].order + 1 == event.order) {
            pointer_events_[pointer_count_ - 1] = event;
        } else if (pointer_count_ < pointer_events_.size()) {
            pointer_events_[pointer_count_++] = event;
        } else {
            reset_ui();
        }
    }
    return consumed;
}

AlmanacInputFrame AlmanacInput::take_frame() noexcept
{
    AlmanacInputFrame frame{};
    frame.reset = std::exchange(reset_, false);
    frame.controller = visible() && controller_;
    frame.key_count = event_count_;
    frame.pointer_count = pointer_count_;
    std::copy_n(events_.begin(), event_count_, frame.keys.begin());
    std::copy_n(pointer_events_.begin(), pointer_count_, frame.pointer.begin());
    event_count_ = pointer_count_ = 0;
    next_order_ = 0;
    focus_menu_ = overflow_ = false;
    return frame;
}

#ifndef PYWEL_ALMANAC_DIRECT2D
bool AlmanacInput::apply(ImGuiIO& io) noexcept
{
    if (std::exchange(reset_, false)) {
        io.ClearEventsQueue();
        io.ClearInputKeys();
        io.ClearInputMouse();
        io.AddFocusEvent(visible());
        if (visible()) {
            for (const auto modifier : {AlmanacKey::shift, AlmanacKey::control}) {
                const auto index = static_cast<std::size_t>(modifier);
                io.AddKeyEvent(key_map[index], routes_[index] == Route::menu);
            }
        }
    }
    if (visible() && controller_) {
        io.BackendFlags |= ImGuiBackendFlags_HasGamepad;
    } else {
        io.BackendFlags &= ~ImGuiBackendFlags_HasGamepad;
    }
    for (std::size_t index = 0; index < event_count_; ++index) {
        const auto& event = events_[index];
        if (event.character) {
            io.AddInputCharacter(static_cast<unsigned int>(event.character));
        } else {
            io.AddKeyEvent(key_map[static_cast<std::size_t>(event.key)], event.down);
        }
    }
    io.MouseDrawCursor = visible();
    for (std::size_t i = 0; i < pointer_count_; ++i) {
        const auto& event = pointer_events_[i];
        io.AddMousePosEvent(event.x * io.DisplaySize.x, event.y * io.DisplaySize.y);
        if (event.button >= 0) {
            io.AddMouseButtonEvent(event.button, event.down);
        }
        if (event.wheel != 0) {
            io.AddMouseWheelEvent(0, event.wheel);
        }
    }
    pointer_count_ = 0;
    next_order_ = 0;
    event_count_ = 0;
    overflow_ = false;
    return std::exchange(focus_menu_, false);
}
#endif

}  // namespace pywel::menu
