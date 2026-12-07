#include "almanac_gamepad_windows.hpp"

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <Xinput.h>
#include <roapi.h>
#include <windows.gaming.input.h>
#include <wrl/client.h>

#pragma comment(lib, "runtimeobject.lib")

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

std::optional<std::uint16_t> read_almanac_windows_gamepad() noexcept
{
    namespace Wgi = ABI::Windows::Gaming::Input;
    using Microsoft::WRL::ComPtr;
    const HRESULT status = RoInitialize(RO_INIT_MULTITHREADED);
    if (FAILED(status) && status != RPC_E_CHANGED_MODE) return std::nullopt;
    struct Apartment {
        HRESULT status;
        ~Apartment() { if (SUCCEEDED(status)) RoUninitialize(); }
    } apartment{status};

    const auto& gamepad_name = RuntimeClass_Windows_Gaming_Input_Gamepad;
    HSTRING_HEADER header{};
    HSTRING name = nullptr;
    ComPtr<Wgi::IGamepadStatics> factory;
    if (FAILED(WindowsCreateStringReference(gamepad_name, static_cast<UINT32>(std::size(gamepad_name) - 1), &header, &name))
        || FAILED(RoGetActivationFactory(name, IID_PPV_ARGS(&factory)))) {
        return std::nullopt;
    }
    ComPtr<ABI::Windows::Foundation::Collections::IVectorView<Wgi::Gamepad*>> pads;
    unsigned count = 0;
    // A single Windows gamepad provides an unambiguous fallback when the
    // game has no XInput sample. Multiple devices keep their game ownership.
    if (FAILED(factory->get_Gamepads(&pads)) || FAILED(pads->get_Size(&count)) || count != 1) {
        return std::nullopt;
    }
    ComPtr<Wgi::IGamepad> pad;
    Wgi::GamepadReading state{};
    if (FAILED(pads->GetAt(0, &pad)) || FAILED(pad->GetCurrentReading(&state))) return std::nullopt;
    struct Mapping {
        Wgi::GamepadButtons native;
        std::uint16_t menu;
    };
    constexpr Mapping mapping[]{
        {Wgi::GamepadButtons_View, XINPUT_GAMEPAD_BACK},
        {Wgi::GamepadButtons_LeftShoulder, XINPUT_GAMEPAD_LEFT_SHOULDER},
        {Wgi::GamepadButtons_RightShoulder, XINPUT_GAMEPAD_RIGHT_SHOULDER},
        {Wgi::GamepadButtons_A, XINPUT_GAMEPAD_A}, {Wgi::GamepadButtons_B, XINPUT_GAMEPAD_B},
        {Wgi::GamepadButtons_X, XINPUT_GAMEPAD_X}, {Wgi::GamepadButtons_Y, XINPUT_GAMEPAD_Y},
        {Wgi::GamepadButtons_DPadUp, XINPUT_GAMEPAD_DPAD_UP}, {Wgi::GamepadButtons_DPadDown, XINPUT_GAMEPAD_DPAD_DOWN},
        {Wgi::GamepadButtons_DPadLeft, XINPUT_GAMEPAD_DPAD_LEFT}, {Wgi::GamepadButtons_DPadRight, XINPUT_GAMEPAD_DPAD_RIGHT},
    };
    std::uint16_t buttons = 0;
    for (const auto [native, menu] : mapping) {
        if (state.Buttons & native) buttons |= menu;
    }
    return buttons;
}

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
