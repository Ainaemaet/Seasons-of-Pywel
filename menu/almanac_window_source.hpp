#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <commctrl.h>

#include <atomic>
#include <cstdint>
#include <memory>

namespace pywel::menu {

struct AlmanacWindowMessage {
    HWND window;
    UINT message;
    WPARAM word;
    LPARAM long_word;
};

struct AlmanacWindowThread {
    DWORD process;
    DWORD thread;
    DWORD window_process;
    DWORD window_thread;
};

// One posted request per window lifetime. A stale message cannot consume a
// new request, even when Windows reuses the same HWND and thread ID.
class AlmanacWindowAttachRequest {
public:
    AlmanacWindowAttachRequest(HWND window, DWORD thread, UINT message, std::uint64_t ticket) noexcept
        : window_(window), thread_(thread), message_(message), ticket_(ticket) {}

    bool begin() noexcept;
    void cancel() noexcept;
    bool consume(const AlmanacWindowMessage& message, DWORD thread, bool removed) noexcept;
    AlmanacWindowMessage message() const noexcept;
    DWORD thread() const noexcept { return thread_; }

private:
    const HWND window_;
    const DWORD thread_;
    const UINT message_;
    const std::uint64_t ticket_;
    std::atomic<bool> pending_{false};
};

// The sink owns its input state. message and drained run on the window thread
// and must finish without pumping messages. stop may run on another thread.
class AlmanacWindowSink {
public:
    virtual ~AlmanacWindowSink() = default;
    virtual bool message(const AlmanacWindowMessage& message) noexcept = 0;
    virtual void stop() noexcept = 0;
    virtual bool drained() const noexcept = 0;
};

// The native implementation uses the Windows subclass API. This interface
// also permits a CPU replay without registering or operating a real window.
class AlmanacWindowApi {
public:
    virtual ~AlmanacWindowApi() = default;
    virtual AlmanacWindowThread thread(HWND window) noexcept = 0;
    virtual bool pin_code(SUBCLASSPROC callback) noexcept = 0;
    virtual UINT retirement_message() noexcept = 0;
    virtual bool install(HWND window, SUBCLASSPROC callback, UINT_PTR id, DWORD_PTR state) noexcept = 0;
    virtual bool read(HWND window, SUBCLASSPROC callback, UINT_PTR id, DWORD_PTR& state) noexcept = 0;
    virtual bool remove(HWND window, SUBCLASSPROC callback, UINT_PTR id) noexcept = 0;
    virtual bool post(const AlmanacWindowMessage& message) noexcept = 0;
    virtual LRESULT forward(const AlmanacWindowMessage& message) noexcept = 0;
};

std::shared_ptr<AlmanacWindowApi> native_almanac_window_api();

// Attach only on the exact swap-chain HWND's owning thread. The host supplies
// that already-qualified HWND. Retirement waits for the sink's paired input
// releases, then removes the callback on the window thread. Pending callbacks
// retain their state and sink until removal is confirmed. The native backend
// pins callback code for the process lifetime. A failed removal retains state.
class AlmanacWindowSource {
public:
    static std::unique_ptr<AlmanacWindowSource> attach(
        HWND window, std::shared_ptr<AlmanacWindowSink> sink,
        std::shared_ptr<AlmanacWindowApi> api) noexcept;
    ~AlmanacWindowSource();
    void retire() noexcept;
    bool attached() const noexcept;
    bool refresh_cursor() noexcept;

private:
    struct State;
    explicit AlmanacWindowSource(std::shared_ptr<State> state) noexcept;
    std::shared_ptr<State> state_;
};

}  // namespace pywel::menu
