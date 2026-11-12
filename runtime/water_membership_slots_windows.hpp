#pragma once

#include "native_water_source.hpp"

namespace pywel {

using WaterMembershipMethod = std::uint8_t (*)(void*, std::uint64_t);

// The owner serializes install and restore and prepares the forwarders before
// installation. A caller may retain a loaded method pointer after restoration,
// so its module and forwarding state must live for the rest of the process.
class WindowsWaterMembershipSlots {
public:
    WindowsWaterMembershipSlots(std::uint64_t image, const NativeWaterMembershipRoute& route,
                                WaterMembershipMethod presence, WaterMembershipMethod active) noexcept;
    WindowsWaterMembershipSlots(const WindowsWaterMembershipSlots&) = delete;
    WindowsWaterMembershipSlots& operator=(const WindowsWaterMembershipSlots&) = delete;

    bool install() noexcept;
    bool restore() noexcept;
    bool needs_restore() const noexcept;

private:
    struct Slot {
        std::uint64_t address;
        void* original;
        void* replacement;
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
    std::array<Slot, 4> slots_;
    std::array<Page, 4> pages_{};
    std::uint32_t page_bytes_ = 0;
};

}  // namespace pywel
