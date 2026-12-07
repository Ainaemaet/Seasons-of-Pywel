#include "field_mapped_sites_windows.hpp"

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include <algorithm>
#include <cstring>
#include <limits>

namespace pywel {

WindowsFieldMappedSites::WindowsFieldMappedSites(
    std::uint64_t image, std::uint32_t image_bytes, std::span<const FieldRelayCode> plan,
    FieldSiteExclusion exclusion) noexcept
    : image_(image), image_bytes_(image_bytes), exclusion_(exclusion),
      site_count_(plan.size() <= sites_.size() ? plan.size() : 0)
{
    if (site_count_) {
        std::ranges::copy(plan, sites_.begin());
    }
}

std::uint64_t WindowsFieldMappedSites::page_at(std::uint64_t address) const noexcept
{
    return address - address % page_bytes_;
}

WindowsFieldMappedSites::Page* WindowsFieldMappedSites::find_page(std::uint64_t address) noexcept
{
    const auto pages = std::span(pages_).first(page_count_);
    const auto page = std::ranges::find(pages, page_at(address), &Page::address);
    return page == pages.end() ? nullptr : &*page;
}

const FieldRelayCode* WindowsFieldMappedSites::find_site(std::uint64_t address, std::size_t bytes) const noexcept
{
    const auto sites = std::span(sites_).first(site_count_);
    const auto site = std::ranges::find(sites, address, &FieldRelayCode::site);
    return site != sites.end() && site->site_size == bytes ? &*site : nullptr;
}

bool WindowsFieldMappedSites::mapped_page(const Page& page, std::uint32_t protection) const noexcept
{
    MEMORY_BASIC_INFORMATION region{};
    return VirtualQuery(reinterpret_cast<void*>(page.address), &region, sizeof(region))
        && reinterpret_cast<std::uintptr_t>(region.AllocationBase) == image_
        && region.State == MEM_COMMIT && region.Type == MEM_IMAGE && region.Protect == protection;
}

bool WindowsFieldMappedSites::prepare_pages() noexcept
{
    if (!image_ || !site_count_ || !image_bytes_ || image_ > std::numeric_limits<std::uint64_t>::max() - image_bytes_) {
        return false;
    }
    SYSTEM_INFO system{};
    GetSystemInfo(&system);
    page_bytes_ = system.dwPageSize;
    page_count_ = 0;
    if (page_bytes_ < sites_.front().original.size()) {
        return false;
    }
    for (const auto& site : std::span(sites_).first(site_count_)) {
        if (site.site < image_ || site.site - image_ >= image_bytes_ || site.site_size < 5
            || site.site_size > site.original.size() || site.site_size > image_bytes_ - (site.site - image_)) {
            return false;
        }
        const auto last = site.site + site.site_size - 1;
        for (const auto address : {page_at(site.site), page_at(last)}) {
            if (!find_page(address)) {
                Page page{address};
                if (!mapped_page(page, PAGE_EXECUTE_READ)) {
                    return false;
                }
                pages_[page_count_++] = page;
            }
        }
    }
    return true;
}

bool WindowsFieldMappedSites::acquire(void* context) noexcept
{
    auto& sites = *static_cast<WindowsFieldMappedSites*>(context);
    if (sites.held_ || !sites.exclusion_.acquire || !sites.exclusion_.finish || !sites.prepare_pages()) {
        return false;
    }
    sites.held_ = sites.exclusion_.acquire(sites.exclusion_.context);
    return sites.held_;
}

bool WindowsFieldMappedSites::make_writable(Page& page) noexcept
{
    if (page.writable) {
        return mapped_page(page, PAGE_EXECUTE_READWRITE);
    }
    if (!mapped_page(page, PAGE_EXECUTE_READ)) {
        return false;
    }
    DWORD original = 0;
    if (!VirtualProtect(reinterpret_cast<void*>(page.address), page_bytes_,
                        PAGE_EXECUTE_READWRITE | PAGE_TARGETS_NO_UPDATE, &original)) {
        return false;
    }
    page.original_protection = original;
    page.writable = true;
    return original == PAGE_EXECUTE_READ;
}

std::size_t WindowsFieldMappedSites::read(
    void* context, std::uint64_t address, std::span<std::uint8_t> output) noexcept
{
    auto& sites = *static_cast<WindowsFieldMappedSites*>(context);
    if (!sites.held_ || !sites.find_site(address, output.size())) {
        return 0;
    }
    const auto* first = sites.find_page(address);
    const auto* last = sites.find_page(address + output.size() - 1);
    if (!first || !last || !sites.mapped_page(*first, first->writable ? PAGE_EXECUTE_READWRITE : PAGE_EXECUTE_READ)
        || (last != first && !sites.mapped_page(*last, last->writable ? PAGE_EXECUTE_READWRITE : PAGE_EXECUTE_READ))) {
        return 0;
    }
    std::memcpy(output.data(), reinterpret_cast<const void*>(address), output.size());
    return output.size();
}

bool WindowsFieldMappedSites::write(
    void* context, std::uint64_t address, std::span<const std::uint8_t> input) noexcept
{
    auto& sites = *static_cast<WindowsFieldMappedSites*>(context);
    const auto* site = sites.held_ ? sites.find_site(address, input.size()) : nullptr;
    if (!site || (!std::ranges::equal(input, std::span(site->original).first(input.size()))
                  && !std::ranges::equal(input, std::span(site->redirect).first(input.size())))) {
        return false;
    }
    auto* first = sites.find_page(address);
    auto* last = sites.find_page(address + input.size() - 1);
    if (!first || !last || !sites.make_writable(*first) || (last != first && !sites.make_writable(*last))) {
        return false;
    }
    std::memcpy(reinterpret_cast<void*>(address), input.data(), input.size());
    first->dirty = true;
    last->dirty = true;
    return true;
}

bool WindowsFieldMappedSites::finish(void* context) noexcept
{
    auto& sites = *static_cast<WindowsFieldMappedSites*>(context);
    if (!sites.held_) {
        return false;
    }
    const auto pages = std::span(sites.pages_).first(sites.page_count_);
    for (auto& page : pages) {
        if (page.writable) {
            DWORD previous = 0;
            if (!VirtualProtect(reinterpret_cast<void*>(page.address), sites.page_bytes_,
                                page.original_protection | PAGE_TARGETS_NO_UPDATE, &previous)) {
                return false;
            }
            page.writable = false;
        }
    }
    for (auto& page : pages) {
        if (page.dirty) {
            if (!FlushInstructionCache(GetCurrentProcess(), reinterpret_cast<void*>(page.address), sites.page_bytes_)) {
                return false;
            }
            page.dirty = false;
        }
    }
    sites.held_ = !sites.exclusion_.finish(sites.exclusion_.context);
    return !sites.held_;
}

}  // namespace pywel
