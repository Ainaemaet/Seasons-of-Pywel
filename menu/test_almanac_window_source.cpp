#include "almanac_window_source.hpp"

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

}  // namespace

int main()
try {
    require(native_almanac_window_api() != nullptr, "the native API backend did not construct");
    check_admission();
    check_foreign_thread_retirement();
    check_failed_retirement_and_destroy();
    std::cout << "Verified owned-window admission, copied messages and callback retirement with CPU doubles\n";
    return 0;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
