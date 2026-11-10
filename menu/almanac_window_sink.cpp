#include "almanac_window_sink.hpp"

#include <array>

namespace pywel::menu {
namespace {

class NativeFocusApi final : public AlmanacWindowFocusApi {
public:
    bool focused(HWND window) noexcept override
    {
        return GetFocus() == window && GetForegroundWindow() == window;
    }

    bool keyboard_idle() noexcept override
    {
        std::array<BYTE, 256> keys{};
        if (!GetKeyboardState(keys.data())) {
            return false;
        }
        for (const auto key : keys) {
            if (key & 0x80) {
                return false;
            }
        }
        return true;
    }
};

}  // namespace

std::shared_ptr<AlmanacWindowFocusApi> native_almanac_window_focus_api()
{
    static const auto api = std::make_shared<NativeFocusApi>();
    return api;
}

AlmanacWindowInputSink::AlmanacWindowInputSink(
    HWND window, std::shared_ptr<AlmanacWindowInput> input, std::shared_ptr<AlmanacWindowFocusApi> api) noexcept
    : window_(window), input_(std::move(input)), api_(std::move(api))
{}

bool AlmanacWindowInputSink::message(const AlmanacWindowMessage& message) noexcept
{
    const std::lock_guard lock{mutex_};
    if (!window_ || message.window != window_ || !input_ || !api_) {
        return false;
    }
    const auto window = reinterpret_cast<std::uint64_t>(window_);
    const bool focus_lost = message.message == WM_KILLFOCUS
        || (message.message == WM_ACTIVATEAPP && message.word == FALSE);
    const bool focused = !focus_lost && api_->focused(window_);
    if (!focused) {
        armed_ = false;
        input_->set_keyboard_idle_focus(window, false);
    }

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
    if (!armed_ && focused && api_->keyboard_idle()) {
        armed_ = input_->set_keyboard_idle_focus(window, true);
        if (message.word != VK_F8 || (message.message != WM_KEYUP && message.message != WM_SYSKEYUP)) {
            opener_held_ = false;
        }
    }

    if ((message.message == WM_KEYDOWN || message.message == WM_KEYUP || message.message == WM_SYSKEYUP)
        && message.word == VK_F8 && event) {
        if (event->down) {
            if (!opener_held_ && !event->repeat && focused && !stopped_ && input_->renderer_ready()) {
                opener_held_ = true;
            }
            return opener_held_ || consumed;
        }
        const bool owned = opener_held_;
        opener_held_ = false;
        if (owned && message.message == WM_KEYUP && armed_ && focused && !stopped_) {
            input_->set_open(window, !input_->visible());
        }
        return owned || consumed;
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
    return !opener_held_ && (!input_ || !input_->keyboard_capture_pending());
}

}  // namespace pywel::menu
