#include "field_gateway_pages_windows.hpp"

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include <algorithm>
#include <cstring>
#include <limits>

namespace pywel {
namespace {

constexpr std::uint64_t relative_limit = std::numeric_limits<std::int32_t>::max();
constexpr auto range_count = std::tuple_size_v<decltype(GeneratedFieldGateway::ranges)>;
using FunctionTable = std::array<RUNTIME_FUNCTION, range_count + 1>;

struct PreparedFunctionTable {
    FunctionTable entries{};
    DWORD count = 0;
};

void* reserve_between(std::uint64_t lower, std::uint64_t upper, std::uint64_t granularity,
                      std::size_t bytes) noexcept
{
    for (auto at = lower; at < upper && bytes <= upper - at;) {
        MEMORY_BASIC_INFORMATION region{};
        if (!VirtualQuery(reinterpret_cast<void*>(at), &region, sizeof(region))) {
            break;
        }
        const auto base = reinterpret_cast<std::uintptr_t>(region.BaseAddress);
        if (base >= upper || region.RegionSize > std::numeric_limits<std::uint64_t>::max() - base) {
            break;
        }
        const auto end = std::min<std::uint64_t>(upper, base + region.RegionSize);
        if (end <= at) {
            break;
        }
        if (region.State == MEM_FREE) {
            const auto first = std::max<std::uint64_t>(at, base);
            const auto padding = (granularity - first % granularity) % granularity;
            if (padding <= end - first && bytes <= end - first - padding) {
                if (auto* allocated = VirtualAlloc(reinterpret_cast<void*>(first + padding), bytes,
                                                   MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE)) {
                    return allocated;
                }
            }
        }
        at = end;
    }
    return nullptr;
}

std::optional<PreparedFunctionTable> make_function_table(const WindowsFieldRelay& relay,
                                                         std::uint32_t capacity) noexcept
{
    const auto& image = relay.image;
    if (image.used < 4 || image.used > image.bytes.size() || image.used > capacity) {
        return std::nullopt;
    }
    PreparedFunctionTable functions{};
    std::uint32_t previous_end = 0;
    const auto append = [&](const GatewayUnwindRange& range) {
        if (range.begin != previous_end || range.end <= range.begin || range.end > image.used
            || (range.unwind & 3) != 0 || range.unwind > image.used - 4) {
            return false;
        }
        functions.entries[functions.count++] = {range.begin, range.end, range.unwind};
        previous_end = range.end;
        return true;
    };
    const auto prefix_size = relay.code.prefix_size;
    if (image.prefix.has_value() != (prefix_size != 0)) {
        return std::nullopt;
    }
    if (image.prefix && (prefix_size != relay.code.site_size || prefix_size > relay.code.original.size()
        || image.prefix->end != prefix_size || !append(*image.prefix)
        || relay.code.replay_size != 1 || relay.code.resume[0] != 0xc3
        || !std::ranges::equal(std::span(image.bytes).first(prefix_size), std::span(relay.code.original).first(prefix_size)))) {
        return std::nullopt;
    }
    for (const auto& range : image.ranges) {
        if (!append(range)) {
            return std::nullopt;
        }
    }
    const auto replay = image.ranges.back();
    if (relay.code.replay != relay.gateway + replay.begin || relay.code.replay_size != replay.end - replay.begin
        || relay.code.replay_size > relay.code.resume.size()
        || !std::ranges::equal(std::span(image.bytes).subspan(replay.begin, relay.code.replay_size),
                               std::span(relay.code.resume).first(relay.code.replay_size))) {
        return std::nullopt;
    }
    return functions;
}

}  // namespace

WindowsFieldGatewayPages::~WindowsFieldGatewayPages()
{
    release();
}

bool WindowsFieldGatewayPages::reserve(std::uint64_t image, std::uint32_t image_bytes, std::size_t slots) noexcept
{
    if (allocation_ || image_bytes == 0 || image_bytes > relative_limit || slots == 0
        || slots > water_transport_relay_count) {
        return false;
    }
    SYSTEM_INFO system{};
    GetSystemInfo(&system);
    const auto minimum = reinterpret_cast<std::uintptr_t>(system.lpMinimumApplicationAddress);
    const auto maximum = reinterpret_cast<std::uintptr_t>(system.lpMaximumApplicationAddress);
    if (image < minimum || image > maximum || image_bytes > maximum - image
        || system.dwPageSize <= sizeof(FunctionTable) || system.dwAllocationGranularity == 0) {
        return false;
    }

    const auto image_end = image + image_bytes;
    const auto lower = std::max<std::uint64_t>(minimum, image_end > relative_limit ? image_end - relative_limit : 0);
    const auto upper = image + std::min<std::uint64_t>(maximum - image, relative_limit);
    const auto bytes = static_cast<std::size_t>(system.dwPageSize) * slots;
    allocation_ = reserve_between(image_end, upper, system.dwAllocationGranularity, bytes);
    if (!allocation_) {
        allocation_ = reserve_between(lower, image, system.dwAllocationGranularity, bytes);
    }
    if (!allocation_) {
        return false;
    }
    image_ = image;
    image_bytes_ = image_bytes;
    page_bytes_ = system.dwPageSize;
    capacity_ = page_bytes_ - static_cast<std::uint32_t>(sizeof(FunctionTable));
    slots_ = slots;
    return true;
}

std::uint64_t WindowsFieldGatewayPages::address(std::size_t slot) const noexcept
{
    return reinterpret_cast<std::uintptr_t>(allocation_) + slot * page_bytes_;
}

std::optional<WindowsFieldRelayPlacement> WindowsFieldGatewayPages::placement(
    std::size_t slot, std::uint32_t site_rva) const noexcept
{
    if (!allocation_ || slot >= slots_ || site_rva >= image_bytes_) {
        return std::nullopt;
    }
    return WindowsFieldRelayPlacement{site_rva, address(slot), capacity_};
}

bool WindowsFieldGatewayPages::add(void* context, std::size_t slot, const WindowsFieldRelay& relay) noexcept
{
    auto& pages = *static_cast<WindowsFieldGatewayPages*>(context);
    if (!pages.allocation_ || slot != pages.registered_ || slot >= pages.slots_
        || relay.gateway != pages.address(slot) || relay.code.site < pages.image_
        || relay.code.site - pages.image_ >= pages.image_bytes_ || relay.code.site_size < 5
        || relay.code.site_size > pages.image_bytes_ - (relay.code.site - pages.image_)) {
        return false;
    }
    const auto functions = make_function_table(relay, pages.capacity_);
    if (!functions) {
        return false;
    }
    auto* page = reinterpret_cast<std::uint8_t*>(relay.gateway);
    auto* table = reinterpret_cast<PRUNTIME_FUNCTION>(page + pages.capacity_);
    DWORD previous = 0;
    if (!VirtualProtect(page, pages.page_bytes_, PAGE_READWRITE, &previous)) {
        return false;
    }
    std::memcpy(page, relay.image.bytes.data(), relay.image.used);
    std::memcpy(table, functions->entries.data(), sizeof(FunctionTable));
    if (!VirtualProtect(page, pages.page_bytes_, PAGE_EXECUTE_READ, &previous)
        || !FlushInstructionCache(GetCurrentProcess(), page, relay.image.used)
        || !RtlAddFunctionTable(table, functions->count, relay.gateway)) {
        return false;
    }
    ++pages.registered_;
    return true;
}

bool WindowsFieldGatewayPages::remove(void* context, std::size_t slot) noexcept
{
    auto& pages = *static_cast<WindowsFieldGatewayPages*>(context);
    if (!pages.registered_ || slot != pages.registered_ - 1) {
        return false;
    }
    auto* table = reinterpret_cast<PRUNTIME_FUNCTION>(pages.address(slot) + pages.capacity_);
    if (!RtlDeleteFunctionTable(table)) {
        return false;
    }
    --pages.registered_;
    return true;
}

bool WindowsFieldGatewayPages::release() noexcept
{
    if (registered_ || (allocation_ && !VirtualFree(allocation_, 0, MEM_RELEASE))) {
        return false;
    }
    allocation_ = nullptr;
    return true;
}

}  // namespace pywel
