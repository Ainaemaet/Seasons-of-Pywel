#include "almanac_window_input.hpp"

namespace pywel::menu {

AlmanacWindowInput::AlmanacWindowInput(std::uint64_t window) noexcept
    : input_(window), keyboard_(input_, window), gamepad_(input_, window)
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

bool AlmanacWindowInput::visible() const noexcept
{
    const std::lock_guard lock{mutex_};
    return input_.visible();
}

bool AlmanacWindowInput::apply(ImGuiIO& io) noexcept
{
    const std::lock_guard lock{mutex_};
    return input_.apply(io);
}

}  // namespace pywel::menu
