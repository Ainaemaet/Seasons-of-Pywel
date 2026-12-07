#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

struct ImGuiIO;

namespace pywel::menu {

// Normalized keys. The event source merges physical Shift and Ctrl keys,
// selects one controller, and leaves system shortcuts outside this route.
enum class AlmanacKey : std::uint8_t {
    tab, left, right, up, down, page_up, page_down, home, end, backspace, erase,
    enter, escape, space, shift, control, a, c, v, x, y, z,
    zero, one, two, three, four, five, six, seven, eight, nine, minus, plus, decimal,
    pad_up, pad_down, pad_left, pad_right, pad_accept, pad_cancel, pad_left_face, pad_top_face,
    pad_left_shoulder, pad_right_shoulder,
    count,
};

struct AlmanacInputFrame {
    struct KeyEvent { AlmanacKey key; bool down; char32_t character; std::size_t order = 0; };
    struct PointerEvent { float x, y, wheel; int button; bool down; std::size_t order = 0; };
    std::array<KeyEvent, 64> keys{};
    std::array<PointerEvent, 64> pointer{};
    std::size_t key_count = 0, pointer_count = 0;
    bool reset = false;
    bool controller = false;
};

// Called by the serialized, qualified game input owner. This class does
// not poll a device, read another window, or install a platform hook.
class AlmanacInput {
public:
    explicit AlmanacInput(std::uint64_t window) noexcept;
    void set_renderer_ready(bool ready) noexcept;
    bool set_open(std::uint64_t window, bool open) noexcept;
    // On focus gain, held is the complete set of supported held keys.
    bool set_focus(std::uint64_t window, bool focused, std::span<const AlmanacKey> held = {}) noexcept;
    // On connection, held is the complete set of supported held pad keys.
    bool set_controller(std::uint64_t window, bool connected, std::span<const AlmanacKey> held = {}) noexcept;
    bool visible() const noexcept;
    bool renderer_ready() const noexcept;
    bool keyboard_capture_pending() const noexcept;
    bool pointer_capture_pending() const noexcept;

    // True means the corresponding event belongs to the Almanac. Repeats
    // and releases stay with the same owner as the original press.
    bool key(std::uint64_t window, AlmanacKey key, bool down) noexcept;
    bool text(std::uint64_t window, AlmanacKey source, char32_t character) noexcept;
    bool pointer(std::uint64_t window, float x, float y, int button, bool down, float wheel) noexcept;

    // Apply before NewFrame on the private context. True requests UI focus.
    bool apply(ImGuiIO& io) noexcept;
    AlmanacInputFrame take_frame() noexcept;

private:
    enum class Route : std::uint8_t { up, game, menu };
    using Event = AlmanacInputFrame::KeyEvent;
    static constexpr auto keys = static_cast<std::size_t>(AlmanacKey::count);
    static constexpr auto first_pad = static_cast<std::size_t>(AlmanacKey::pad_up);

    bool matches(std::uint64_t window) const noexcept;
    bool reconcile(std::span<const AlmanacKey> held, std::size_t first) noexcept;
    void reset_ui() noexcept;
    void enqueue(Event event) noexcept;

    std::uint64_t window_;
    std::array<Route, keys> routes_{};
    std::array<Event, 64> events_{};
    std::size_t event_count_ = 0;
    using PointerEvent = AlmanacInputFrame::PointerEvent;
    std::array<PointerEvent, 64> pointer_events_{};
    std::array<Route, 5> pointer_buttons_{};
    std::size_t pointer_count_ = 0;
    std::size_t next_order_ = 0;
    bool ready_ = false;
    bool focused_ = false;
    bool open_ = false;
    bool controller_ = false;
    bool reset_ = true;
    bool focus_menu_ = false;
    bool overflow_ = false;
};

}  // namespace pywel::menu
