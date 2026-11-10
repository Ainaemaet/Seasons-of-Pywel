#include "almanac_keyboard_windows.hpp"

#define WIN32_LEAN_AND_MEAN
#include <windows.h>

namespace pywel::menu {
namespace {

std::optional<AlmanacKey> decode_key(std::uintptr_t key) noexcept
{
    using Key = AlmanacKey;
    if (key >= '0' && key <= '9') {
        return static_cast<Key>(static_cast<unsigned>(Key::zero) + (key - '0'));
    }
    if (key >= VK_NUMPAD0 && key <= VK_NUMPAD9) {
        return static_cast<Key>(static_cast<unsigned>(Key::zero) + (key - VK_NUMPAD0));
    }
    switch (key) {
    case VK_TAB: return Key::tab;
    case VK_LEFT: return Key::left;
    case VK_RIGHT: return Key::right;
    case VK_UP: return Key::up;
    case VK_DOWN: return Key::down;
    case VK_PRIOR: return Key::page_up;
    case VK_NEXT: return Key::page_down;
    case VK_HOME: return Key::home;
    case VK_END: return Key::end;
    case VK_BACK: return Key::backspace;
    case VK_DELETE: return Key::erase;
    case VK_RETURN: return Key::enter;
    case VK_ESCAPE: return Key::escape;
    case VK_SPACE: return Key::space;
    case VK_SHIFT: case VK_LSHIFT: case VK_RSHIFT: return Key::shift;
    case VK_CONTROL: case VK_LCONTROL: case VK_RCONTROL: return Key::control;
    case 'A': return Key::a;
    case 'C': return Key::c;
    case 'V': return Key::v;
    case 'X': return Key::x;
    case 'Y': return Key::y;
    case 'Z': return Key::z;
    case VK_OEM_MINUS: case VK_SUBTRACT: return Key::minus;
    case VK_OEM_PLUS: case VK_ADD: return Key::plus;
    case VK_OEM_PERIOD: case VK_DECIMAL: return Key::decimal;
    default: return std::nullopt;
    }
}

}  // namespace

std::optional<AlmanacKeyboardEvent> decode_almanac_key_message(
    std::uint32_t message, std::uintptr_t virtual_key, std::uint32_t flags) noexcept
{
    const bool down = message == WM_KEYDOWN;
    if (!down && message != WM_KEYUP) {
        return std::nullopt;
    }
    const bool previous = (flags & (1u << 30)) != 0;
    const bool release = (flags & (1u << 31)) != 0;
    const auto scan = static_cast<std::uint16_t>((flags >> 16) & 0x1ff);
    if (release == down || (release && !previous) || (scan & 0xff) == 0) {
        return std::nullopt;
    }
    return AlmanacKeyboardEvent{decode_key(virtual_key), scan, down, down && previous};
}

}  // namespace pywel::menu
