#pragma once

#include "field_redirect.hpp"

namespace pywel {

struct FieldSiteExclusion {
    void* context;
    // Exclude other execution and writers from the source spans. A failed
    // finish retains exclusion, including after all page permissions restore.
    bool (*acquire)(void*) noexcept;
    bool (*finish)(void*) noexcept;
};

// A source backend for the current process's mapped image. The caller owns
// the execution exclusion and retains this object until the transaction is idle.
class WindowsFieldMappedSites {
public:
    WindowsFieldMappedSites(std::uint64_t image, std::uint32_t image_bytes,
                            std::span<const FieldRelayCode> plan, FieldSiteExclusion exclusion) noexcept;
    WindowsFieldMappedSites(const WindowsFieldMappedSites&) = delete;
    WindowsFieldMappedSites& operator=(const WindowsFieldMappedSites&) = delete;

    FieldRedirectBackend backend() noexcept { return {this, acquire, finish, read, write}; }

private:
    struct Page {
        std::uint64_t address;
        std::uint32_t original_protection = 0;
        bool writable = false;
        bool dirty = false;
    };

    static bool acquire(void*) noexcept;
    static bool finish(void*) noexcept;
    static std::size_t read(void*, std::uint64_t, std::span<std::uint8_t>) noexcept;
    static bool write(void*, std::uint64_t, std::span<const std::uint8_t>) noexcept;

    std::uint64_t page_at(std::uint64_t address) const noexcept;
    Page* find_page(std::uint64_t address) noexcept;
    const FieldRelayCode* find_site(std::uint64_t address, std::size_t bytes) const noexcept;
    bool prepare_pages() noexcept;
    bool mapped_page(const Page& page, std::uint32_t protection) const noexcept;
    bool make_writable(Page& page) noexcept;

    const std::uint64_t image_;
    const std::uint32_t image_bytes_;
    const FieldSiteExclusion exclusion_;
    std::array<FieldRelayCode, water_transport_relay_count> sites_{};
    std::array<Page, 2 * water_transport_relay_count> pages_{};
    const std::size_t site_count_;
    std::size_t page_count_ = 0;
    std::uint32_t page_bytes_ = 0;
    bool held_ = false;
};

}  // namespace pywel
