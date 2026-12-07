#pragma once

#include "almanac_window_input.hpp"
#include "almanac_window_source.hpp"

#include <bitset>
#include <mutex>

namespace pywel::menu {

class AlmanacWindowFocusApi {
public:
    virtual ~AlmanacWindowFocusApi() = default;
    virtual bool focused(HWND window) noexcept = 0;
    virtual bool keyboard_idle(bool allow_opener_keys = false) noexcept = 0;
    virtual bool opener_modifiers() noexcept = 0;
    virtual void menu_cursor(bool visible) noexcept = 0;
    virtual UINT raw_input_type(LPARAM packet) noexcept = 0;
    virtual bool client_point(HWND window, POINT point, bool screen, float& x, float& y) noexcept = 0;
};

std::shared_ptr<AlmanacWindowFocusApi> native_almanac_window_focus_api();

// Construct with a shared input lifetime, including an aliasing shared_ptr
// when the renderer owns that input. Source callbacks run on the window
// thread. The opener toggles on release after a focused Ctrl+Shift press.
class AlmanacWindowInputSink final : public AlmanacWindowSink {
public:
    AlmanacWindowInputSink(HWND window, std::shared_ptr<AlmanacWindowInput> input,
                           std::shared_ptr<AlmanacWindowFocusApi> api,
                           void (*opened)() noexcept = nullptr,
                           bool window_shortcut = true) noexcept;
    bool message(const AlmanacWindowMessage& message) noexcept override;
    void stop() noexcept override;
    bool drained() const noexcept override;

private:
    HWND window_;
    std::shared_ptr<AlmanacWindowInput> input_;
    std::shared_ptr<AlmanacWindowFocusApi> api_;
    void (*opened_)() noexcept;
    bool window_shortcut_;
    mutable std::mutex mutex_;
    bool stopped_ = false;
    bool armed_ = false;
    std::uint16_t opener_scan_ = 0;
    std::bitset<512> extra_keys_;
    bool cursor_visible_ = false;
};

}  // namespace pywel::menu
