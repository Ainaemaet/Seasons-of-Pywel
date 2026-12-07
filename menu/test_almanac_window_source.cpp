#define NOMINMAX
#include "almanac_window_source.hpp"
#include "almanac_window_sink.hpp"
#include <Xinput.h>
#ifndef PYWEL_ALMANAC_DIRECT2D
#include <imgui.h>
#endif

#include <iostream>
#include <stdexcept>
#include <vector>

namespace {

using namespace pywel::menu;

void require(bool condition, const char* message)
{
    if (!condition) {
        throw std::runtime_error(message);
    }
}

struct Sink final : AlmanacWindowSink {
    bool held = false;
    bool stopped = false;
    unsigned messages = 0;
    AlmanacWindowMessage last{};

    bool message(const AlmanacWindowMessage& copied) noexcept override
    {
        last = copied;
        ++messages;
        if (copied.message == WM_KEYUP && held) {
            held = false;
            return true;
        }
        return false;
    }

    void stop() noexcept override { stopped = true; }
    bool drained() const noexcept override { return !held; }
};

struct Api final : AlmanacWindowApi {
    HWND window = reinterpret_cast<HWND>(0x1234);
    AlmanacWindowThread owner{10, 20, 10, 20};
    SUBCLASSPROC callback = nullptr;
    UINT_PTR id = 0;
    DWORD_PTR reference = 0;
    bool pin_ok = true;
    bool install_ok = true;
    bool remove_ok = true;
    bool post_ok = true;
    unsigned pins = 0;
    unsigned installs = 0;
    unsigned removals = 0;
    unsigned forwards = 0;
    std::vector<AlmanacWindowMessage> posted;

    AlmanacWindowThread thread(HWND target) noexcept override
    {
        return target == window ? owner : AlmanacWindowThread{};
    }

    bool pin_code(SUBCLASSPROC) noexcept override { ++pins; return pin_ok; }
    UINT retirement_message() noexcept override { return 0xc123; }

    bool install(HWND target, SUBCLASSPROC procedure, UINT_PTR tag, DWORD_PTR state) noexcept override
    {
        ++installs;
        if (target != window || !install_ok || callback) {
            return false;
        }
        callback = procedure;
        id = tag;
        reference = state;
        return true;
    }

    bool read(HWND target, SUBCLASSPROC procedure, UINT_PTR tag, DWORD_PTR& state) noexcept override
    {
        if (target != window || callback != procedure || tag != id || !callback) {
            return false;
        }
        state = reference;
        return true;
    }

    bool remove(HWND target, SUBCLASSPROC procedure, UINT_PTR tag) noexcept override
    {
        ++removals;
        if (target != window || callback != procedure || tag != id || !remove_ok) {
            return false;
        }
        callback = nullptr;
        reference = 0;
        return true;
    }

    bool post(const AlmanacWindowMessage& copied) noexcept override
    {
        if (post_ok) {
            posted.push_back(copied);
        }
        return post_ok;
    }

    LRESULT forward(const AlmanacWindowMessage&) noexcept override { ++forwards; return 77; }

    LRESULT send(UINT message, WPARAM word = 0, LPARAM long_word = 0)
    {
        require(callback != nullptr, "fixture sent through a removed callback");
        return callback(window, message, word, long_word, id, reference);
    }
};

struct FocusApi final : AlmanacWindowFocusApi {
    HWND window = reinterpret_cast<HWND>(0x1234);
    bool active = true;
    bool idle = true;
    bool only_opener = false;
    bool modifiers = true;
    bool cursor = false;
    void menu_cursor(bool visible) noexcept override { cursor = visible; }
    UINT raw_input_type(LPARAM packet) noexcept override { return static_cast<UINT>(packet); }
    bool focused(HWND target) noexcept override { return target == window && active; }
    bool keyboard_idle(bool allow_opener_keys) noexcept override { return idle || (allow_opener_keys && only_opener); }
    bool opener_modifiers() noexcept override { return modifiers; }
    bool client_point(HWND target, POINT point, bool, float& x, float& y) noexcept override
    {
        x = static_cast<float>(point.x) / 480.0f;
        y = static_cast<float>(point.y) / 270.0f;
        return target == window;
    }
};

LPARAM key_flags(unsigned scan, bool release = false, bool repeat = false)
{
    auto flags = (static_cast<std::uint32_t>(scan) << 16) | 1u;
    if (release || repeat) {
        flags |= 1u << 30;
    }
    if (release) {
        flags |= 1u << 31;
    }
    return static_cast<LPARAM>(flags);
}

unsigned keyboard_opens = 0;

void check_typed_window_sink()
{
    require(native_almanac_window_focus_api() != nullptr, "native focus API did not construct");
    auto api = std::make_shared<Api>();
    auto focus = std::make_shared<FocusApi>();
    const auto window = reinterpret_cast<std::uint64_t>(api->window);
    auto input = std::make_shared<AlmanacWindowInput>(window);
    input->set_renderer_ready(true);
    auto sink = std::make_shared<AlmanacWindowInputSink>(
        api->window, input, focus, []() noexcept { ++keyboard_opens; });
    auto source = AlmanacWindowSource::attach(api->window, sink, api);
    require(source && api->send(WM_NULL) == 77 && !input->visible(), "window input did not arm while closed");
    focus->idle = false;
    focus->modifiers = false;
    require(api->send(WM_KEYDOWN, 'L', key_flags(0x26)) == 77
            && api->send(WM_KEYUP, 'L', key_flags(0x26, true)) == 77 && !input->visible(),
            "a letter without Ctrl+Shift was intercepted");
    focus->modifiers = true;
    require(api->send(WM_KEYDOWN, VK_F8, key_flags(0x42)) == 77
            && api->send(WM_KEYUP, VK_F8, key_flags(0x42, true)) == 77,
            "the obsolete F8 key was intercepted");
    require(api->send(WM_KEYDOWN, 'L', key_flags(0x26)) == 0 && !input->visible()
            && api->send(WM_KEYDOWN, 'L', key_flags(0x26, false, true)) == 0,
            "the opener repeated or passed its captured press");
    focus->idle = true;
    require(api->send(WM_KEYUP, 'L', key_flags(0x26, true)) == 0 && input->visible() && keyboard_opens == 1 && focus->cursor,
            "Ctrl+Shift+L release did not open the focused Almanac and show its cursor");
    require(sink->message({api->window, WM_INPUT, RIM_INPUT, RIM_TYPEKEYBOARD})
        && sink->message({api->window, WM_INPUT, RIM_INPUT, RIM_TYPEMOUSE}),
        "raw game keyboard or mouse input reached gameplay while the book was open");
    require(api->send(WM_KEYDOWN, 'W', key_flags(0x11)) == 0
        && api->send(WM_KEYUP, 'W', key_flags(0x11, true)) == 0,
        "movement key reached gameplay while the book was open");
    focus->idle = false;
    require(api->send(WM_KEYDOWN, VK_CONTROL, key_flags(0x1d)) == 0 && !sink->drained(),
            "a typed keyboard press did not reach the synchronized input");
#ifdef PYWEL_ALMANAC_DIRECT2D
    const auto keyboard = input->take_frame();
    require(keyboard.key_count == 1 && keyboard.keys[0].key == AlmanacKey::control
        && keyboard.keys[0].down, "the book did not receive its captured modifier");
#else
    const std::unique_ptr<ImGuiContext, void (*)(ImGuiContext*)> context{
        ImGui::CreateContext(), ImGui::DestroyContext};
    auto& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.LogFilename = nullptr;
    io.DisplaySize = {960, 540};
    io.DeltaTime = 1.0f / 60.0f;
    io.ConfigInputTrickleEventQueue = false;
    io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
    input->apply(io);
    ImGui::NewFrame();
    require(io.KeyCtrl, "the window source did not deliver its captured modifier into ImGui");
    ImGui::EndFrame();
#endif
    require(api->send(WM_MOUSEMOVE, 0, MAKELPARAM(120, 60)) == 0
        && api->send(WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(120, 60)) == 0,
        "the Almanac did not capture mouse motion and click");
#ifdef PYWEL_ALMANAC_DIRECT2D
    const auto mouse = input->take_frame();
    require(mouse.pointer_count == 2 && mouse.pointer[1].x == .25f && mouse.pointer[1].y == (120.0f / 540)
        && mouse.pointer[1].button == 0 && mouse.pointer[1].down,
        "the book did not receive the normalized click");
#else
    input->apply(io);
    ImGui::NewFrame();
    require(io.MouseDrawCursor && io.MousePos.x == 240 && io.MousePos.y == 120 && io.MouseDown[0],
        "the menu pointer was not scaled from the client to the swap chain");
    ImGui::EndFrame();
#endif
    require(api->send(WM_LBUTTONUP, 0, MAKELPARAM(120, 60)) == 0, "the game received the captured mouse release");
#ifdef PYWEL_ALMANAC_DIRECT2D
    const auto released = input->take_frame();
    require(released.pointer_count == 1 && released.pointer[0].button == 0 && !released.pointer[0].down,
        "the book did not receive the captured mouse release");
#else
    input->apply(io);
    ImGui::NewFrame();
    require(!io.MouseDown[0], "mouse release did not reach the Almanac");
    ImGui::EndFrame();
#endif
    require(api->send(WM_CHAR, '1', key_flags(0x2)) == 0,
            "a character leaked to gameplay while the book was open");
    require(api->send(WM_KEYDOWN, '1', key_flags(0x2)) == 0
        && api->send(WM_CHAR, '1', key_flags(0x2)) == 0
        && api->send(WM_KEYUP, '1', key_flags(0x2, true)) == 0,
        "captured numeric text did not reach the Almanac");
    require(api->send(WM_SYSKEYUP, VK_CONTROL, key_flags(0x1d, true)) == 0 && !input->keyboard_capture_pending(),
            "a system-key release lost the owner of an ordinary press");
    const auto at = MAKELPARAM(120, 60);
    const auto side_one = MAKEWPARAM(MK_XBUTTON1, XBUTTON1);
    const auto side_two = MAKEWPARAM(MK_XBUTTON2, XBUTTON2);
    require(input->set_open(window, false) && api->send(WM_XBUTTONDOWN, side_one, at) == 77,
            "a side button press reached the closed Almanac");
    require(input->set_open(window, true) && api->send(WM_XBUTTONUP, MAKEWPARAM(0, XBUTTON1), at) == 77,
            "the open Almanac swallowed a side button release paired with gameplay");
    require(api->send(WM_XBUTTONDOWN, side_one, at) == TRUE
        && api->send(WM_XBUTTONDBLCLK, side_two, at) == TRUE,
        "side mouse buttons reached gameplay with the Almanac open");
    require(input->set_open(window, false) && api->send(WM_XBUTTONUP, MAKEWPARAM(0, XBUTTON1), at) == TRUE
        && api->send(WM_XBUTTONUP, MAKEWPARAM(0, XBUTTON2), at) == TRUE
        && !input->pointer_capture_pending(), "a side button release escaped after closing the Almanac");
    require(input->set_open(window, true), "could not reopen for the controller checks");
    std::cout << "Side buttons kept the owner of each press across opening and closing.\n";
    input->controller(window, 0);
    require(input->controller(window, XINPUT_GAMEPAD_A) == 0, "controller fixture did not capture A");
    focus->active = false;
    api->send(WM_KILLFOCUS);
    require(!input->visible() && !focus->cursor, "focus loss left menu capture or cursor active");
    focus->active = true;
    focus->idle = true;
    api->send(WM_SETFOCUS);
    require(input->visible() && input->controller(window, XINPUT_GAMEPAD_A) == 0,
            "focus regain lost the last copied controller snapshot");
    input->controller(window, 0);
    require(input->set_open(window, false), "could not reset the menu for the gamepad chord");
    constexpr auto lb = XINPUT_GAMEPAD_LEFT_SHOULDER;
    constexpr auto view = XINPUT_GAMEPAD_BACK;
    require(input->controller(window, view) == view && input->controller(window, lb | view) == (lb | view)
            && !input->visible(), "View then LB opened the Almanac");
    require(input->controller(window, lb) == lb && input->controller(window, lb | view) == lb
            && input->visible() && input->controller(window, lb | view) == lb && input->visible(),
            "LB then View did not open once");
    input->controller(window, lb);
    require(input->controller(window, lb | view) == lb && !input->visible(),
            "a fresh View press while holding LB did not close the Almanac");
    input->controller(window, 0);
    require(input->set_open(window, true), "could not reopen for the retirement check");

    focus->idle = false;
    require(api->send(WM_KEYDOWN, VK_SHIFT, key_flags(0x2a)) == 0, "retirement fixture did not capture Shift");
    source->retire();
    require(source->attached() && !input->visible() && !sink->drained(),
            "source retirement discarded a paired key or left the menu open");
    focus->idle = true;
    require(api->send(WM_KEYUP, VK_SHIFT, key_flags(0x2a, true)) == 0
            && !source->attached() && sink->drained(), "captured release did not finish typed source retirement");
}

void check_first_focused_chord()
{
    auto api = std::make_shared<Api>();
    auto focus = std::make_shared<FocusApi>();
    const auto window = reinterpret_cast<std::uint64_t>(api->window);
    auto input = std::make_shared<AlmanacWindowInput>(window);
    input->set_renderer_ready(true);
    auto sink = std::make_shared<AlmanacWindowInputSink>(api->window, input, focus);
    auto source = AlmanacWindowSource::attach(api->window, sink, api);
    require(source != nullptr, "first chord fixture did not attach");
    focus->idle = false;
    require(api->send(WM_KEYDOWN, 'L', key_flags(0x26)) == 77
        && api->send(WM_KEYUP, 'L', key_flags(0x26, true)) == 77 && !input->visible(),
        "a fresh chord armed the Almanac while an unrelated key was held");
    focus->only_opener = true;
    require(api->send(WM_KEYDOWN, 'L', key_flags(0x26)) == 0 && !input->visible()
        && api->send(WM_KEYUP, 'L', key_flags(0x26, true)) == 0 && input->visible(),
        "the first focused Ctrl+Shift+L required an earlier idle window message");
}

void check_foreground_sampling()
{
    using Event = AlmanacShortcutEvent;
    auto api = std::make_shared<Api>();
    auto focus = std::make_shared<FocusApi>();
    const auto window = reinterpret_cast<std::uint64_t>(api->window);
    auto input = std::make_shared<AlmanacWindowInput>(window);
    auto sink = std::make_shared<AlmanacWindowInputSink>(api->window, input, focus, nullptr, false);
    auto source = AlmanacWindowSource::attach(api->window, sink, api);
    require(source != nullptr, "foreground shortcut fixture did not attach");
    const auto sample = [&](bool active, bool letter, bool modifiers, bool alt = false) {
        return input->sample_keyboard_shortcut(window, active, letter, modifiers, alt);
    };
    require(sample(true, false, false) == Event::none, "shortcut armed before the renderer was ready");
    input->set_renderer_ready(true);
    require(sample(true, true, true) == Event::none && sample(true, false, true) == Event::armed
        && !input->visible(), "a chord held at activation opened the Almanac");
    require(sample(true, true, false) == Event::none && sample(true, true, true) == Event::none
        && sample(true, false, true) == Event::armed && !input->visible(), "modifiers pressed after L opened the menu");
    require(sample(true, true, true) == Event::pressed && sample(true, true, true) == Event::none,
        "a held chord did not produce one press");
    require(sample(false, true, true) == Event::none && sample(true, true, true) == Event::none
        && sample(true, false, true) == Event::armed && !input->visible(), "a chord survived leaving the game foreground");
    require(sample(true, true, true) == Event::pressed && sample(true, false, true, true) == Event::none
        && sample(true, false, false) == Event::armed && !input->visible(), "an Alt shortcut opened the menu");

    focus->idle = false;
    focus->only_opener = true;
    require(sample(true, true, true) == Event::pressed && api->send(WM_KEYDOWN, 'L', key_flags(0x26)) == 0
        && api->send(WM_KEYUP, 'L', key_flags(0x26, true)) == 0 && !input->visible(),
        "the message route toggled a shortcut owned by the sampler");
    require(sample(true, false, true) == Event::opened && input->visible()
        && sample(true, false, true) == Event::none, "foreground shortcut did not open exactly once");
    require(sample(true, true, true) == Event::pressed && sample(true, false, false) == Event::closed
        && !input->visible(), "the next foreground chord did not close the Almanac");

    input->sample_keyboard_shortcut(window, false, false, false, false);
    require(sample(true, false, false) == Event::armed, "a fresh foreground sample did not establish focus");
    constexpr auto lb = XINPUT_GAMEPAD_LEFT_SHOULDER;
    constexpr auto view = XINPUT_GAMEPAD_BACK;
    require(input->game_controller(window, 0, lb) == lb
        && input->game_controller(window, 0, lb | view) == lb && input->visible(),
        "the controller could not open the foreground menu before an idle window message");
    std::cout << "Foreground sampling passed keyboard, focus loss, Alt, duplicate prevention and controller-first replay.\n";
}

void check_idle_focus_and_opener()
{
    auto api = std::make_shared<Api>();
    auto focus = std::make_shared<FocusApi>();
    const auto window = reinterpret_cast<std::uint64_t>(api->window);
    auto input = std::make_shared<AlmanacWindowInput>(window);
    input->set_renderer_ready(true);
    auto sink = std::make_shared<AlmanacWindowInputSink>(api->window, input, focus);
    auto source = AlmanacWindowSource::attach(api->window, sink, api);
    require(source != nullptr, "idle fixture did not attach");
    focus->idle = false;
    require(api->send(WM_KEYDOWN, 'L', key_flags(0x26, false, true)) == 77,
            "an opener held before attachment was captured");
    focus->idle = true;
    require(api->send(WM_KEYUP, 'L', key_flags(0x26, true)) == 77 && !input->visible(),
            "an unseen opener press toggled the menu");
    focus->idle = false;
    require(api->send(WM_KEYDOWN, 'L', key_flags(0x26)) == 0, "fresh opener was not captured");
    focus->active = false;
    api->send(WM_KILLFOCUS);
    focus->active = true;
    focus->idle = true;
    api->send(WM_SETFOCUS);
    require(sink->drained() && !input->visible(), "idle focus regain retained an opener released elsewhere");
    focus->idle = false;
    require(api->send(WM_KEYDOWN, VK_F6, key_flags(0x40)) == 77
        && api->send(WM_KEYUP, VK_F6, key_flags(0x40, true)) == 77 && !input->visible(),
        "the other mod's Ctrl+Shift+F6 was intercepted");
    require(api->send(WM_KEYDOWN, 'L', key_flags(0x26)) == 0, "configured opener did not rearm after focus");
    focus->idle = true;
    require(api->send(WM_SYSKEYUP, 'L', key_flags(0x26, true)) == 0 && !input->visible(),
            "system completion of an opener toggled the Almanac");
    sink->stop();
    focus->idle = false;
    require(api->send(WM_KEYDOWN, 'L', key_flags(0x26)) == 77, "a retired sink captured a new opener");
    focus->idle = true;
    require(api->send(WM_KEYUP, 'L', key_flags(0x26, true)) == 77 && !input->visible(),
            "a retired sink reopened the Almanac");
}

void check_game_controller_chord()
{
    constexpr std::uint64_t window = 0x1234;
    constexpr std::uint16_t lb = XINPUT_GAMEPAD_LEFT_SHOULDER;
    constexpr std::uint16_t back = XINPUT_GAMEPAD_BACK;
    AlmanacWindowInput input(window);
    input.set_renderer_ready(true);
    require(input.set_keyboard_idle_focus(window, true), "the game window did not focus");
    require(input.game_controller(window, 1, lb | back) == (lb | back) && !input.visible(),
            "a simultaneous press opened the Almanac");
    require(input.game_controller(window, 2, lb) == lb
        && input.game_controller(window, 3, back) == back && !input.visible(),
        "buttons on separate controllers opened the Almanac");
    require(input.game_controller(window, 2, lb | back) == lb && input.visible()
        && input.game_controller(window, 2, lb | back) == lb && input.visible(),
        "the selected chord did not open once and mask its Back press");
    input.game_controller_lost(window, 1);
    require(input.game_controller(window, 1, lb) == lb
        && input.game_controller(window, 1, lb | back) == (lb | back) && input.visible(),
        "an unrelated controller replaced the selected controller");
    require(input.game_controller(window, 2, lb) == lb
        && input.game_controller(window, 2, lb | back) == lb && !input.visible(),
        "the second selected chord did not close the Almanac");
    input.game_controller_lost(window, 2);
    require(input.game_controller(window, 0, lb) == lb
        && input.game_controller(window, 0, lb | back) == lb && input.visible(),
        "a disconnected controller prevented a different controller from opening");
}

void check_game_controller_packets()
{
    constexpr std::uint64_t window = 0x1234;
    AlmanacWindowInput input(window);
    input.set_renderer_ready(true);
    require(input.set_keyboard_idle_focus(window, true), "packet fixture window did not focus");
    const XINPUT_STATE held{8, {XINPUT_GAMEPAD_A, 10, 20, 1000, -2000, 3000, -4000}};
    const auto read = [&](DWORD user = 0, bool foreground = true) {
        auto state = held;
        input.filter_game_controller(window, user, state, foreground);
        return state;
    };
    require(read().dwPacketNumber == 8 && read().Gamepad.sThumbLX == 1000,
            "ordinary game polling changed the native packet");
    require(input.set_open(window, true), "packet fixture could not open the book");
    const auto neutral = read();
    require(neutral.dwPacketNumber == 9 && !neutral.Gamepad.wButtons
        && !neutral.Gamepad.bLeftTrigger && !neutral.Gamepad.bRightTrigger
        && !neutral.Gamepad.sThumbLX && !neutral.Gamepad.sThumbLY
        && !neutral.Gamepad.sThumbRX && !neutral.Gamepad.sThumbRY && read().dwPacketNumber == 9,
        "game could ignore a neutral packet or see a gameplay control while the book is open");
    require(read(1, false).dwPacketNumber == 8 && read(1, false).Gamepad.sThumbLX == 1000,
            "another foreground window caused a game input change");
    require(input.set_open(window, false) && read().dwPacketNumber == 10 && read().Gamepad.sThumbLX == 1000,
            "the still-held stick did not return in a new packet after closing");
    input.game_controller_disconnected(window, 0);
    require(read().dwPacketNumber == 8, "a reconnected controller inherited the previous packet sequence");
}

void check_admission()
{
    auto api = std::make_shared<Api>();
    auto sink = std::make_shared<Sink>();
    api->owner.window_process = 11;
    require(!AlmanacWindowSource::attach(api->window, sink, api) && api->pins == 0,
            "another process's window was admitted");
    api->owner.window_process = 10;
    api->owner.window_thread = 21;
    require(!AlmanacWindowSource::attach(api->window, sink, api) && api->pins == 0,
            "attachment was attempted from another thread");
    api->owner.window_thread = 20;
    api->install_ok = false;
    require(!AlmanacWindowSource::attach(api->window, sink, api) && !api->callback,
            "failed callback installation left a source");
    api->install_ok = true;
    auto source = AlmanacWindowSource::attach(api->window, sink, api);
    require(source && source->attached() && !AlmanacWindowSource::attach(api->window, sink, api),
            "duplicate attachment was accepted");
    require(api->send(WM_KEYDOWN, 0x41, 0x12345678) == 77 && sink->last.word == 0x41
            && sink->last.long_word == 0x12345678 && api->forwards == 1,
            "a copied message was altered or its original route was lost");
    sink->held = true;
    source->retire();
    require(source->attached() && sink->stopped && api->removals == 0,
            "retirement discarded a captured press");
    require(api->send(WM_KEYUP) == 0 && !source->attached() && api->removals == 1
            && api->forwards == 1, "paired release did not finish retirement");
}

void check_foreign_thread_retirement()
{
    auto api = std::make_shared<Api>();
    auto sink = std::make_shared<Sink>();
    const std::weak_ptr<Sink> lifetime = sink;
    auto source = AlmanacWindowSource::attach(api->window, sink, api);
    require(source != nullptr, "retirement fixture did not attach");
    api->owner.thread = 99;
    source.reset();
    sink.reset();
    require(!lifetime.expired() && api->removals == 0 && api->posted.size() == 1,
            "pending native callback lost its sink or was removed from the wrong thread");
    const auto retirement = api->posted.front();
    api->owner.thread = 20;
    require(api->send(retirement.message, retirement.word + 1, retirement.long_word) == 77
            && api->callback, "an unrelated private message retired the callback");
    require(api->send(retirement.message, retirement.word, retirement.long_word) == 0
            && !api->callback && lifetime.expired(), "the window-thread handoff did not release its retained sink");
}

void check_failed_retirement_and_destroy()
{
    auto api = std::make_shared<Api>();
    auto sink = std::make_shared<Sink>();
    auto source = AlmanacWindowSource::attach(api->window, sink, api);
    require(source != nullptr, "retry fixture did not attach");
    api->remove_ok = false;
    source->retire();
    require(source->attached(), "a failed removal was recorded as completed");
    api->remove_ok = true;
    require(api->send(WM_NULL) == 77 && !source->attached(), "callback removal was not retried on its thread");

    source = AlmanacWindowSource::attach(api->window, sink, api);
    require(source != nullptr, "destroy fixture did not attach");
    sink->held = true;
    api->owner.thread = 99;
    api->post_ok = false;
    const std::weak_ptr<Sink> lifetime = sink;
    source.reset();
    sink.reset();
    require(!lifetime.expired() && api->callback, "failed posting released a live native reference");
    api->owner.thread = 20;
    require(api->send(WM_NCDESTROY) == 77 && !api->callback && lifetime.expired(),
            "window destruction lost the original callback or retained the removed sink");
}

void check_window_thread_handoff()
{
    const auto window = reinterpret_cast<HWND>(0x1234);
    const auto other_window = reinterpret_cast<HWND>(0x1235);
    constexpr DWORD thread = 20;
    constexpr UINT message_id = 0xc1a4;
    AlmanacWindowAttachRequest old{window, thread, message_id, 41};
    AlmanacWindowAttachRequest next{window, thread, message_id, 42};
    AlmanacWindowAttachRequest invalid{window, thread, WM_NULL, 43};
    const auto old_message = old.message();
    const auto next_message = next.message();
    require(!invalid.begin() && old.begin() && !old.begin(), "invalid or duplicate request was queued");
    require(!old.consume(old_message, thread, false)
            && !old.consume(old_message, thread + 1, true)
            && !old.consume({other_window, message_id, old_message.word, 0}, thread, true)
            && !old.consume({window, message_id + 1, old_message.word, 0}, thread, true)
            && !old.consume({window, message_id, old_message.word, 1}, thread, true),
            "a peek, another thread, or an altered message consumed the request");
    old.cancel();
    require(!old.consume(old_message, thread, true) && next.begin()
            && !next.consume(old_message, thread, true) && next.consume(next_message, thread, true)
            && !next.consume(next_message, thread, true),
            "a canceled, stale or duplicate message was admitted");
    require(next.begin() && next.consume(next_message, thread, true),
            "the live window could not retry a handoff after a busy callback");
}

}  // namespace

int main()
try {
    require(native_almanac_window_api() != nullptr, "the native API backend did not construct");
    check_typed_window_sink();
    check_first_focused_chord();
    check_foreground_sampling();
    check_idle_focus_and_opener();
    check_game_controller_chord();
    check_game_controller_packets();
    check_admission();
    check_foreign_thread_retirement();
    check_window_thread_handoff();
    check_failed_retirement_and_destroy();
    std::cout << "Verified owned-window admission, queued attachment, copied messages and callback retirement with CPU doubles\n";
    return 0;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
