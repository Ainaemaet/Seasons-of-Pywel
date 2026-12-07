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

bool valid_scan(std::uint16_t scan) noexcept
{
    return scan < 512 && (scan & 0xff) != 0;
}

bool valid_key(std::optional<AlmanacKey> key) noexcept
{
    return !key || *key < AlmanacKey::pad_up;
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

AlmanacKeyboard::AlmanacKeyboard(AlmanacInput& input, std::uint64_t window) noexcept
    : input_(input), window_(window)
{}

bool AlmanacKeyboard::route(std::uint64_t window, const AlmanacKeyboardEvent& event) noexcept
{
    if (window == 0 || window != window_ || !valid_scan(event.scan)) {
        return false;
    }
    auto& press = presses_[event.scan];
    if (event.down) {
        if (press.key) {
            return press.owned;
        }
        // An unseen repeat belongs to the original recipient of the press.
        if (event.repeat || !event.key || !valid_key(event.key)) {
            return false;
        }
        press.key = event.key;
        press.owned = input_.key(window, *press.key, true);
        ++counts_[static_cast<std::size_t>(*press.key)];
        return press.owned;
    }
    if (!press.key) {
        return false;
    }
    const bool owned = press.owned;
    if (--counts_[static_cast<std::size_t>(*press.key)] == 0) {
        input_.key(window, *press.key, false);
    }
    press = {};
    return owned;
}

bool AlmanacKeyboard::focus(std::uint64_t window, bool focused,
                            std::span<const AlmanacKeyboardEvent> held,
                            std::span<const AlmanacKey> pad_held) noexcept
{
    if (window == 0 || window != window_) {
        return false;
    }
    if (focused_ == focused) {
        return true;
    }
    if (!focused) {
        focused_ = false;
        return input_.set_focus(window, false);
    }

    auto next_presses = std::array<Press, scan_count>{};
    auto next_counts = std::array<std::uint16_t, key_count>{};
    auto retained = std::array<bool, key_count>{};
    auto seen = std::array<bool, scan_count>{};
    std::array<AlmanacKey, static_cast<std::size_t>(AlmanacKey::count)> normalized{};
    std::size_t count = 0;
    for (const auto& event : held) {
        if (!event.down || !valid_scan(event.scan) || !valid_key(event.key) || seen[event.scan]) {
            return false;
        }
        seen[event.scan] = true;
        const auto key = presses_[event.scan].key ? presses_[event.scan].key : event.key;
        if (!key) {
            continue;
        }
        next_presses[event.scan].key = key;
        const auto index = static_cast<std::size_t>(*key);
        retained[index] = retained[index] || presses_[event.scan].key.has_value();
        if (next_counts[index]++ == 0) {
            normalized[count++] = *key;
        }
    }
    std::array<bool, static_cast<std::size_t>(AlmanacKey::count)> pad_seen{};
    for (const auto key : pad_held) {
        const auto index = static_cast<std::size_t>(key);
        if (index < key_count || index >= pad_seen.size() || pad_seen[index]) {
            return false;
        }
        pad_seen[index] = true;
        normalized[count++] = key;
    }

    // Validate focus reconciliation on a value copy before committing either
    // physical state or normalized ownership.
    auto next_input = input_;
    for (std::size_t index = 0; index < key_count; ++index) {
        if (counts_[index] && !retained[index]) {
            next_input.key(window, static_cast<AlmanacKey>(index), false);
        }
    }
    if (!next_input.set_focus(window, true, {normalized.data(), count})) {
        return false;
    }
    for (auto& press : next_presses) {
        if (press.key) {
            press.owned = next_input.key(window, *press.key, true);
        }
    }
    input_ = next_input;
    presses_ = next_presses;
    counts_ = next_counts;
    focused_ = true;
    return true;
}

}  // namespace pywel::menu
