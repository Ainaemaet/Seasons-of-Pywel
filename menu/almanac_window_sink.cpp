#include "almanac_window_sink.hpp"

#include <algorithm>
#include <array>
#include <windowsx.h>

namespace pywel::menu {
namespace {

class NativeFocusApi final : public AlmanacWindowFocusApi {
public:
    bool focused(HWND window) noexcept override
    {
        return GetFocus() == window && GetForegroundWindow() == window;
    }

    bool opener_modifiers() noexcept override
    {
        return (GetKeyState(VK_CONTROL) & 0x8000) && (GetKeyState(VK_SHIFT) & 0x8000)
            && !(GetKeyState(VK_MENU) & 0x8000);
    }

    bool client_point(HWND window, POINT point, bool screen, float& x, float& y) noexcept override
    {
        RECT rect{};
        if ((screen && !ScreenToClient(window, &point)) || !GetClientRect(window, &rect)
            || rect.right <= 0 || rect.bottom <= 0) {
            return false;
        }
        x = static_cast<float>(point.x) / static_cast<float>(rect.right);
        y = static_cast<float>(point.y) / static_cast<float>(rect.bottom);
        return true;
    }

    void menu_cursor(bool visible) noexcept override
    {
        if (visible && !hide_calls_) {
            have_clip_ = GetClipCursor(&clip_) != FALSE;
            if (have_clip_) ClipCursor(nullptr);
            previous_cursor_ = SetCursor(nullptr);
            do {
                ++hide_calls_;
            } while (ShowCursor(FALSE) >= 0 && hide_calls_ < 32);
        }
        if (visible) {
            SetCursor(nullptr);
        } else if (hide_calls_) {
            while (hide_calls_ > 0) {
                ShowCursor(TRUE);
                --hide_calls_;
            }
            if (GetForegroundWindow() == cursor_window_) {
                SetCursor(previous_cursor_);
                if (have_clip_) ClipCursor(&clip_);
            }
            have_clip_ = false;
            previous_cursor_ = nullptr;
        }
        cursor_window_ = visible ? GetForegroundWindow() : nullptr;
    }

    UINT raw_input_type(LPARAM packet) noexcept override
    {
        RAWINPUTHEADER raw{};
        UINT bytes = sizeof(raw);
        return GetRawInputData(reinterpret_cast<HRAWINPUT>(packet), RID_HEADER, &raw, &bytes,
                               sizeof(raw)) == sizeof(raw) ? raw.dwType : UINT_MAX;
    }

    bool keyboard_idle(bool allow_opener_keys) noexcept override
    {
        std::array<BYTE, 256> keys{};
        if (!GetKeyboardState(keys.data())) {
            return false;
        }
        constexpr std::array<std::size_t, 7> opener_keys{'L', VK_CONTROL, VK_LCONTROL, VK_RCONTROL,
                                                         VK_SHIFT, VK_LSHIFT, VK_RSHIFT};
        for (std::size_t key = 0; key < keys.size(); ++key) {
            if ((keys[key] & 0x80)
                && (!allow_opener_keys || std::ranges::find(opener_keys, key) == opener_keys.end())) {
                return false;
            }
        }
        return true;
    }

private:
    RECT clip_{};
    HWND cursor_window_ = nullptr;
    int hide_calls_ = 0;
    HCURSOR previous_cursor_ = nullptr;
    bool have_clip_ = false;
};

}  // namespace

std::shared_ptr<AlmanacWindowFocusApi> native_almanac_window_focus_api()
{
    return std::make_shared<NativeFocusApi>();
}

AlmanacWindowInputSink::AlmanacWindowInputSink(
    HWND window, std::shared_ptr<AlmanacWindowInput> input, std::shared_ptr<AlmanacWindowFocusApi> api,
    void (*opened)() noexcept, bool window_shortcut) noexcept
    : window_(window), input_(std::move(input)), api_(std::move(api)), opened_(opened), window_shortcut_(window_shortcut)
{}

bool AlmanacWindowInputSink::message(const AlmanacWindowMessage& message) noexcept
{
    const std::lock_guard lock{mutex_};
    if (!window_ || message.window != window_ || !input_ || !api_) {
        return false;
    }
    const auto window = reinterpret_cast<std::uint64_t>(window_);
    const bool focus_lost = message.message == WM_NCDESTROY || message.message == WM_KILLFOCUS
        || (message.message == WM_ACTIVATEAPP && message.word == FALSE);
    const bool focused = !focus_lost && api_->focused(window_);
    if (!focused) {
        armed_ = false;
        extra_keys_.reset();
        input_->set_keyboard_idle_focus(window, false);
    }

    const auto sync_cursor = [&] {
        const bool visible = focused && !stopped_ && input_->visible();
        if (visible != cursor_visible_ || (visible && message.message == WM_SETCURSOR)) {
            api_->menu_cursor(visible);
            cursor_visible_ = visible;
        }
        return visible;
    };
    const bool visible = sync_cursor();
    auto event = decode_almanac_key_message(message.message, message.word,
                                            static_cast<std::uint32_t>(message.long_word));
    // A system-key release may complete a press captured as an ordinary key.
    if (message.message == WM_SYSKEYUP) {
        event = decode_almanac_key_message(WM_KEYUP, message.word,
                                           static_cast<std::uint32_t>(message.long_word));
    }
    bool consumed = false;
    if (event) {
        consumed = input_->keyboard(window, *event);
    }
    const bool owns_event = event && opener_scan_ && event->scan == opener_scan_;
    const bool was_armed = armed_;
    const bool fresh_opener = focused && !stopped_ && !opener_scan_ && event && event->down && !event->repeat
        && message.word == 'L' && api_->opener_modifiers() && input_->renderer_ready();
    // A focused game window may deliver the chord before delivering an idle
    // message. A fresh press can arm it if only the shortcut keys are held.
    if (!armed_ && focused && (api_->keyboard_idle() || (fresh_opener && api_->keyboard_idle(true)))) {
        armed_ = input_->set_keyboard_idle_focus(window, true);
        if (!owns_event || event->down) {
            opener_scan_ = 0;
        }
    }

    if (owns_event && !event->down) {
        opener_scan_ = 0;
        if (window_shortcut_ && message.message == WM_KEYUP && was_armed && focused && !stopped_) {
            const bool opening = !input_->visible();
            if (input_->set_open(window, opening)) {
                sync_cursor();
                if (opening && opened_) opened_();
            }
        }
        return true;
    }
    if (owns_event) {
        return true;
    }
    if (fresh_opener && armed_) {
        opener_scan_ = event->scan;
        return true;
    }
    if (event && !event->key) {
        const auto scan = event->scan;
        if (event->down && !event->repeat && visible) extra_keys_.set(scan);
        if (extra_keys_.test(scan)) {
            if (!event->down) extra_keys_.reset(scan);
            return true;
        }
    }
    if (message.message == WM_CHAR && visible) {
        input_->text(window, static_cast<char32_t>(message.word));
        return true;
    }
    if (message.message == WM_SETCURSOR && LOWORD(message.long_word) == HTCLIENT && visible) {
        return true;
    }
    switch (message.message) {
    case WM_MOUSEMOVE:
    case WM_MOUSEWHEEL:
    case WM_LBUTTONDOWN: case WM_LBUTTONDBLCLK: case WM_LBUTTONUP:
    case WM_RBUTTONDOWN: case WM_RBUTTONDBLCLK: case WM_RBUTTONUP:
    case WM_MBUTTONDOWN: case WM_MBUTTONDBLCLK: case WM_MBUTTONUP:
    case WM_XBUTTONDOWN: case WM_XBUTTONDBLCLK: case WM_XBUTTONUP: {
        POINT point{GET_X_LPARAM(message.long_word), GET_Y_LPARAM(message.long_word)};
        const bool wheel = message.message == WM_MOUSEWHEEL;
        float x = 0, y = 0;
        if (!api_->client_point(window_, point, wheel, x, y)) {
            return false;
        }
        int button = message.message >= WM_LBUTTONDOWN && message.message <= WM_MBUTTONDBLCLK
            ? static_cast<int>((message.message - WM_LBUTTONDOWN) / 3) : -1;
        bool down = button >= 0 && (message.message - WM_LBUTTONDOWN) % 3 != 1;
        if (message.message >= WM_XBUTTONDOWN && message.message <= WM_XBUTTONDBLCLK) {
            const auto side = GET_XBUTTON_WPARAM(message.word);
            if (side != XBUTTON1 && side != XBUTTON2) return false;
            button = side == XBUTTON1 ? 3 : 4;
            down = message.message != WM_XBUTTONUP;
        }
        return input_->pointer(window, x, y, button, down,
                               wheel ? static_cast<float>(GET_WHEEL_DELTA_WPARAM(message.word)) / WHEEL_DELTA : 0);
    }
    case WM_INPUT:
        if (visible) {
            const auto type = api_->raw_input_type(message.long_word);
            return type == RIM_TYPEMOUSE || type == RIM_TYPEKEYBOARD;
        }
        break;
    default: break;
    }
    return consumed;
}

void AlmanacWindowInputSink::stop() noexcept
{
    const std::lock_guard lock{mutex_};
    stopped_ = true;
    if (input_) {
        input_->set_open(reinterpret_cast<std::uint64_t>(window_), false);
    }
}

bool AlmanacWindowInputSink::drained() const noexcept
{
    const std::lock_guard lock{mutex_};
    return !opener_scan_ && extra_keys_.none() && !cursor_visible_
        && (!input_ || (!input_->keyboard_capture_pending() && !input_->pointer_capture_pending()));
}

}  // namespace pywel::menu
