#include "image_dispatch_slots_windows.hpp"

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include <algorithm>

namespace pywel {
namespace {

HMODULE mapped_image(const void* address, DWORD protection) noexcept
{
    MEMORY_BASIC_INFORMATION info{};
    if (!address || VirtualQuery(address, &info, sizeof(info)) != sizeof(info)
        || info.State != MEM_COMMIT || info.Type != MEM_IMAGE || info.Protect != protection) {
        return nullptr;
    }
    return static_cast<HMODULE>(info.AllocationBase);
}

bool read_pointer(std::uint64_t address, void*& value) noexcept
{
    SIZE_T copied = 0;
    return ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<const void*>(address),
                             &value, sizeof(value), &copied) && copied == sizeof(value);
}

void* exchange_pointer(std::uint64_t address, void* expected, void* replacement) noexcept
{
    return InterlockedCompareExchangePointer(reinterpret_cast<void* volatile*>(address), replacement, expected);
}

}  // namespace

WindowsImageDispatchSlots::WindowsImageDispatchSlots(
    std::uint64_t image, std::span<const WindowsImageDispatchEntry> entries) noexcept
    : image_(image), slot_count_(entries.size() <= slots_.size() ? entries.size() : 0)
{
    static_assert(sizeof(void*) == sizeof(std::uint64_t));
    for (std::size_t i = 0; i < slot_count_; ++i) {
        static_cast<WindowsImageDispatchEntry&>(slots_[i]) = entries[i];
    }
}

bool WindowsImageDispatchSlots::needs_restore() const noexcept
{
    return std::ranges::any_of(slots_, &Slot::owned) || std::ranges::any_of(pages_, &Page::writable);
}

bool WindowsImageDispatchSlots::prepare() noexcept
{
    const auto image = reinterpret_cast<HMODULE>(image_);
    if (!slot_count_ || !image || image != GetModuleHandleW(nullptr)) {
        return false;
    }
    SYSTEM_INFO system{};
    GetSystemInfo(&system);
    page_bytes_ = system.dwPageSize;
    if (!page_bytes_ || page_bytes_ % alignof(void*) != 0) {
        return false;
    }

    pages_ = {};
    std::size_t page_count = 0;
    const auto callback_module = mapped_image(slots_.front().replacement, PAGE_EXECUTE_READ);
    if (!callback_module) {
        return false;
    }
    const auto slots = std::span(slots_).first(slot_count_);
    for (std::size_t index = 0; index < slots.size(); ++index) {
        auto& slot = slots[index];
        const auto previous = slots.first(index);
        void* found = nullptr;
        const auto owner = slot.original_image ? reinterpret_cast<HMODULE>(slot.original_image) : image;
        if (slot.address % alignof(void*) != 0
            || std::ranges::find(previous, slot.address, &Slot::address) != previous.end()
            || std::ranges::find(slots, slot.replacement, &WindowsImageDispatchEntry::original) != slots.end()
            || mapped_image(reinterpret_cast<const void*>(slot.address), PAGE_READONLY) != image
            || mapped_image(slot.original, PAGE_EXECUTE_READ) != owner
            || mapped_image(slot.replacement, PAGE_EXECUTE_READ) != callback_module
            || !read_pointer(slot.address, found) || found != slot.original) {
            return false;
        }
        const auto address = slot.address - slot.address % page_bytes_;
        const auto registered = std::span(pages_).first(page_count);
        const auto page = std::ranges::find(registered, address, &Page::address);
        slot.page = static_cast<std::size_t>(page - registered.begin());
        if (page == registered.end()) {
            pages_[page_count++].address = address;
        }
    }

    // Loaded method pointers may outlive the table entry that published them.
    HMODULE pinned = nullptr;
    return GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
                             reinterpret_cast<LPCWSTR>(slots_.front().replacement), &pinned)
        && pinned == callback_module;
}

bool WindowsImageDispatchSlots::make_writable(Page& page) const noexcept
{
    const auto address = reinterpret_cast<void*>(page.address);
    const auto image = reinterpret_cast<HMODULE>(image_);
    if (page.writable) {
        return mapped_image(address, PAGE_READWRITE) == image;
    }
    DWORD previous = 0;
    if (mapped_image(address, PAGE_READONLY) != image
        || !VirtualProtect(address, page_bytes_, PAGE_READWRITE, &previous)) {
        return false;
    }
    page.original_protection = previous;
    page.writable = true;
    return previous == PAGE_READONLY;
}

bool WindowsImageDispatchSlots::restore_protection(Page& page) const noexcept
{
    if (!page.writable) {
        return true;
    }
    auto* const address = reinterpret_cast<void*>(page.address);
    const auto image = reinterpret_cast<HMODULE>(image_);
    if (mapped_image(address, page.original_protection) == image) {
        page.writable = false;
        return true;
    }
    DWORD previous = 0;
    if (mapped_image(address, PAGE_READWRITE) != image
        || !VirtualProtect(address, page_bytes_, page.original_protection, &previous)) {
        return false;
    }
    page.writable = false;
    return previous == PAGE_READWRITE;
}

bool WindowsImageDispatchSlots::install() noexcept
{
    if (needs_restore() || !prepare()) {
        return false;
    }
    for (auto& slot : std::span(slots_).first(slot_count_)) {
        if (!make_writable(pages_[slot.page])
            || exchange_pointer(slot.address, slot.original, slot.replacement) != slot.original) {
            restore();
            return false;
        }
        slot.owned = true;
    }
    for (auto& page : pages_) {
        if (!restore_protection(page)) {
            restore();
            return false;
        }
    }
    return true;
}

bool WindowsImageDispatchSlots::restore() noexcept
{
    bool exact = true;
    for (auto slot = slots_.rbegin(); slot != slots_.rend(); ++slot) {
        if (!slot->owned) {
            continue;
        }
        void* found = nullptr;
        if (!read_pointer(slot->address, found)) {
            exact = false;
            continue;
        }
        if (found == slot->replacement && make_writable(pages_[slot->page])) {
            const auto previous = exchange_pointer(slot->address, slot->replacement, slot->original);
            found = previous == slot->replacement ? slot->original : previous;
        }
        slot->owned = found != slot->original;
        exact = !slot->owned && exact;
    }
    for (auto& page : pages_) {
        exact = restore_protection(page) && exact;
    }
    return exact;
}

}  // namespace pywel
