#include "almanac_window_source.hpp"

#include <atomic>
#include <utility>

namespace pywel::menu {
namespace {

constexpr UINT_PTR subclass_id = 0x505957454c;
std::atomic<std::uint64_t> next_ticket{1};

class NativeWindowApi final : public AlmanacWindowApi {
public:
    AlmanacWindowThread thread(HWND window) noexcept override
    {
        DWORD process = 0;
        const auto owner = GetWindowThreadProcessId(window, &process);
        return {GetCurrentProcessId(), GetCurrentThreadId(), process, owner};
    }

    bool pin_code(SUBCLASSPROC callback) noexcept override
    {
        HMODULE module = nullptr;
        return GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
                                  reinterpret_cast<LPCWSTR>(callback), &module) != FALSE;
    }

    UINT retirement_message() noexcept override
    {
        return RegisterWindowMessageW(L"PywelClimate.Almanac.RetireWindowSource.1");
    }

    bool install(HWND window, SUBCLASSPROC callback, UINT_PTR id, DWORD_PTR state) noexcept override
    {
        return SetWindowSubclass(window, callback, id, state) != FALSE;
    }

    bool read(HWND window, SUBCLASSPROC callback, UINT_PTR id, DWORD_PTR& state) noexcept override
    {
        return GetWindowSubclass(window, callback, id, &state) != FALSE;
    }

    bool remove(HWND window, SUBCLASSPROC callback, UINT_PTR id) noexcept override
    {
        return RemoveWindowSubclass(window, callback, id) != FALSE;
    }

    bool post(const AlmanacWindowMessage& message) noexcept override
    {
        return PostMessageW(message.window, message.message, message.word, message.long_word) != FALSE;
    }

    LRESULT forward(const AlmanacWindowMessage& message) noexcept override
    {
        return DefSubclassProc(message.window, message.message, message.word, message.long_word);
    }
};

}  // namespace

bool AlmanacWindowAttachRequest::begin() noexcept
{
    return window_ && thread_ && message_ >= 0xc000 && message_ <= 0xffff && ticket_
        && !pending_.exchange(true);
}

void AlmanacWindowAttachRequest::cancel() noexcept
{
    pending_.store(false);
}

bool AlmanacWindowAttachRequest::consume(const AlmanacWindowMessage& message, DWORD thread, bool removed) noexcept
{
    return removed && thread == thread_ && message.window == window_ && message.message == message_
        && message.word == ticket_ && message.long_word == 0 && pending_.exchange(false);
}

AlmanacWindowMessage AlmanacWindowAttachRequest::message() const noexcept
{
    return {window_, message_, static_cast<WPARAM>(ticket_), 0};
}

struct AlmanacWindowSource::State {
    HWND window = nullptr;
    DWORD process = 0;
    DWORD window_thread = 0;
    UINT retire_message = 0;
    std::uint64_t ticket = 0;
    std::shared_ptr<AlmanacWindowSink> sink;
    std::shared_ptr<AlmanacWindowApi> api;
    // Installed callbacks own this reference until their removal is confirmed.
    std::shared_ptr<State> installed_lifetime;
    std::atomic<bool> installed{false};
    std::atomic<bool> retiring{false};

    void stop() noexcept
    {
        if (!retiring.exchange(true)) {
            sink->stop();
        }
    }

    void try_remove(bool destroying = false) noexcept
    {
        const auto owner = api->thread(window);
        if (!installed.load() || owner.process != process || owner.thread != window_thread
            || owner.window_process != process || owner.window_thread != window_thread
            || (!destroying && !sink->drained())) {
            return;
        }
        DWORD_PTR found = 0;
        if (api->read(window, callback, subclass_id, found) && found == reinterpret_cast<DWORD_PTR>(this)
            && api->remove(window, callback, subclass_id)) {
            installed.store(false);
            installed_lifetime.reset();
        }
    }

    static LRESULT CALLBACK callback(HWND window, UINT message, WPARAM word, LPARAM long_word,
                                     UINT_PTR id, DWORD_PTR reference) noexcept
    {
        auto* state = reinterpret_cast<State*>(reference);
        const auto lifetime = state->installed_lifetime;
        const AlmanacWindowMessage copied{window, message, word, long_word};
        if (!lifetime || window != state->window || id != subclass_id) {
            return state->api->forward(copied);
        }
        const bool retirement = state->retiring.load() && message == state->retire_message && word == state->ticket
            && long_word == reinterpret_cast<LPARAM>(state);
        if (message == WM_NCDESTROY) {
            state->sink->message(copied);
            state->stop();
            state->try_remove(true);
        } else if (message == state->retire_message) {
            if (retirement) {
                state->sink->message({window, WM_SETCURSOR, 0, MAKELPARAM(HTCLIENT, WM_MOUSEMOVE)});
                state->try_remove();
                return 0;
            }
        } else {
            const bool consumed = state->sink->message(copied);
            if (state->retiring.load()) {
                state->try_remove();
            }
            if (consumed) {
                if (message == WM_INPUT && GET_RAWINPUT_CODE_WPARAM(word) == RIM_INPUT) {
                    return DefWindowProcW(window, message, word, long_word);
                }
                const bool side_button = message >= WM_XBUTTONDOWN && message <= WM_XBUTTONDBLCLK;
                return message == WM_SETCURSOR || side_button ? TRUE : 0;
            }
        }
        return state->api->forward(copied);
    }
};

std::shared_ptr<AlmanacWindowApi> native_almanac_window_api()
{
    static const auto api = std::make_shared<NativeWindowApi>();
    return api;
}

AlmanacWindowSource::AlmanacWindowSource(std::shared_ptr<State> state) noexcept
    : state_(std::move(state))
{}

std::unique_ptr<AlmanacWindowSource> AlmanacWindowSource::attach(
    HWND window, std::shared_ptr<AlmanacWindowSink> sink, std::shared_ptr<AlmanacWindowApi> api) noexcept
try {
    if (!window || !sink || !api) {
        return nullptr;
    }
    const auto owner = api->thread(window);
    DWORD_PTR prior = 0;
    if (owner.process == 0 || owner.thread == 0 || owner.process != owner.window_process
        || owner.thread != owner.window_thread || api->read(window, State::callback, subclass_id, prior)) {
        return nullptr;
    }
    auto state = std::make_shared<State>();
    state->window = window;
    state->process = owner.process;
    state->window_thread = owner.thread;
    state->retire_message = api->retirement_message();
    state->ticket = next_ticket.fetch_add(1);
    state->sink = std::move(sink);
    state->api = std::move(api);
    if (state->retire_message < 0xc000 || state->retire_message > 0xffff || state->ticket == 0
        || !state->api->pin_code(State::callback)) {
        return nullptr;
    }
    auto source = std::unique_ptr<AlmanacWindowSource>(new AlmanacWindowSource(state));
    state->installed_lifetime = state;
    if (!state->api->install(window, State::callback, subclass_id, reinterpret_cast<DWORD_PTR>(state.get()))) {
        state->installed_lifetime.reset();
        return nullptr;
    }
    state->installed.store(true);
    return source;
} catch (...) {
    return nullptr;
}

AlmanacWindowSource::~AlmanacWindowSource()
{
    retire();
}

void AlmanacWindowSource::retire() noexcept
{
    if (!state_->installed.load()) {
        return;
    }
    state_->stop();
    const auto owner = state_->api->thread(state_->window);
    if (owner.process == state_->process && owner.thread == state_->window_thread) {
        state_->sink->message({state_->window, WM_SETCURSOR, 0, MAKELPARAM(HTCLIENT, WM_MOUSEMOVE)});
        state_->try_remove();
    } else {
        state_->api->post({state_->window, state_->retire_message, static_cast<WPARAM>(state_->ticket),
                           reinterpret_cast<LPARAM>(state_.get())});
    }
}

bool AlmanacWindowSource::refresh_cursor() noexcept
{
    return attached() && state_->api->post({state_->window, WM_SETCURSOR, 0, MAKELPARAM(HTCLIENT, WM_MOUSEMOVE)});
}

bool AlmanacWindowSource::attached() const noexcept
{
    return state_->installed.load();
}

}  // namespace pywel::menu
