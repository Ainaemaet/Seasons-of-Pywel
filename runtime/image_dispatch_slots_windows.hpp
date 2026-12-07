#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

namespace pywel {

struct WindowsImageDispatchEntry {
    std::uint64_t address;
    void* original;
    void* replacement;
    // Nonzero only when the caller has qualified the previous module and method.
    std::uint64_t original_image = 0;
};

// The owner serializes install and restore and prepares the forwarders before
// installation. A caller may retain a loaded method pointer after restoration,
// so its module and forwarding state must live for the rest of the process.
class WindowsImageDispatchSlots {
public:
    WindowsImageDispatchSlots(std::uint64_t image, std::span<const WindowsImageDispatchEntry> entries) noexcept;
    WindowsImageDispatchSlots(const WindowsImageDispatchSlots&) = delete;
    WindowsImageDispatchSlots& operator=(const WindowsImageDispatchSlots&) = delete;

    bool install() noexcept;
    bool restore() noexcept;
    bool needs_restore() const noexcept;

private:
    struct Slot : WindowsImageDispatchEntry {
        std::size_t page = 0;
        bool owned = false;
    };

    struct Page {
        std::uint64_t address = 0;
        std::uint32_t original_protection = 0;
        bool writable = false;
    };

    bool prepare() noexcept;
    bool make_writable(Page& page) const noexcept;
    bool restore_protection(Page& page) const noexcept;

    const std::uint64_t image_;
    static constexpr std::size_t capacity = 9;
    std::array<Slot, capacity> slots_{};
    const std::size_t slot_count_;
    std::array<Page, capacity> pages_{};
    std::uint32_t page_bytes_ = 0;
};

}  // namespace pywel
