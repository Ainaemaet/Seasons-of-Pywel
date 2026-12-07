#pragma once

#include "field_relay_windows.hpp"

namespace pywel {

// Owns only pages allocated for generated gateways in the current process.
// The relay session separately owns source exclusion and path retirement.
class WindowsFieldGatewayPages {
public:
    WindowsFieldGatewayPages() = default;
    ~WindowsFieldGatewayPages();
    WindowsFieldGatewayPages(const WindowsFieldGatewayPages&) = delete;
    WindowsFieldGatewayPages& operator=(const WindowsFieldGatewayPages&) = delete;

    bool reserve(std::uint64_t image, std::uint32_t image_bytes, std::size_t slots) noexcept;
    std::optional<WindowsFieldRelayPlacement> placement(std::size_t slot, std::uint32_t site_rva) const noexcept;
    FieldGatewayRegistry registry() noexcept { return {this, add, remove}; }
    // A live registration keeps its page and unwind data resident. Call only
    // after the session has retired the redirects and every registration.
    bool release() noexcept;

private:
    std::uint64_t address(std::size_t slot) const noexcept;
    static bool add(void*, std::size_t slot, const WindowsFieldRelay& relay) noexcept;
    static bool remove(void*, std::size_t slot) noexcept;

    void* allocation_ = nullptr;
    std::uint64_t image_ = 0;
    std::uint32_t image_bytes_ = 0;
    std::uint32_t page_bytes_ = 0;
    std::uint32_t capacity_ = 0;
    std::size_t slots_ = 0;
    std::size_t registered_ = 0;
};

}  // namespace pywel
