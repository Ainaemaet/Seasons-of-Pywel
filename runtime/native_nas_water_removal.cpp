#include "native_nas_water_removal.hpp"

#include <cstring>

namespace pywel {
namespace {

constexpr std::uintptr_t limit = 0x00007fffffff0000;
constexpr std::uintptr_t owner_slot = 0x410;

bool range(std::uintptr_t address, std::size_t size) noexcept
{
    return address >= 0x10000 && size && size <= limit && address <= limit - size;
}

struct Read {
    NativeRangeReader provider;
    void* context;

    bool operator()(void* out, std::uintptr_t address, std::size_t size) const noexcept
    {
        return provider && range(address, size)
            && provider(context, address, {static_cast<std::uint8_t*>(out), size}) == size;
    }

    template<class T> bool at(std::uintptr_t address, T& value) const noexcept
    {
        return (*this)(&value, address, sizeof(value));
    }

    template<class T> bool is(std::uintptr_t address, T expected) const noexcept
    {
        T value{};
        return at(address, value) && value == expected;
    }
};

std::uintptr_t collection_core(Read read, std::uintptr_t image, std::uintptr_t collection,
                               std::uintptr_t manager, const NativeNasWaterRemovalSites& sites) noexcept
{
    std::uintptr_t core = 0;
    return range(collection, 0x60) && read.is(collection, image + sites.collection_table)
        && read.at(collection + 0x58, core) && range(core, sites.context_offset + 8)
        && read.is(core, image + sites.core_table) && read.is(core + sites.manager_offset, manager) ? core : 0;
}

template<std::size_t N>
bool relative(Read read, std::uintptr_t image, std::uint32_t at, std::uint32_t target,
              const std::array<std::uint8_t, N>& prefix) noexcept
{
    return read.is(image + at, prefix)
        && read.is(image + at + N, target - static_cast<std::uint32_t>(at + N + 4));
}

}  // namespace

bool matches_nas_water_removal_image(
    std::uintptr_t image, NativeRangeReader provider, void* context,
    const NativeNasWaterRemovalSites& sites) noexcept
{
    const Read read{provider, context};
    constexpr std::array<std::uint8_t, 16> consumer{
        0x48,0x89,0x5c,0x24,0x10,0x55,0x56,0x57,0x41,0x54,0x41,0x55,0x41,0x56,0x41,0x57,
    };
    constexpr std::array<std::uint8_t, 1> call{0xe8};
    constexpr std::array<std::uint8_t, 3> queue_receiver{0x49,0x8b,0x8e};
    constexpr std::array<std::uint8_t, 7> lock{0x48,0x83,0xc1,8,0x48,0xff,0x25};
    constexpr std::array<std::uint8_t, 16> remove{
        0x48,0x89,0x5c,0x24,8,0x48,0x89,0x74,0x24,0x18,0x48,0x89,0x7c,0x24,0x20,0x55,
    };
    constexpr std::array<std::uint8_t, 16> weak{
        0x40,0x53,0x48,0x83,0xec,0x20,0x48,0x8b,0x41,8,0x48,0x8b,0xd9,0x48,0x85,0xc0,
    };
    constexpr std::array<std::uint8_t, 16> owner{
        0x48,0x8b,0x41,0x78,0x48,0x85,0xc0,0x74,0x14,0x48,0x8b,0x40,8,0x48,0x85,0xc0,
    };
    if (sites.consumer == nas_water_27031466_removal.consumer) {
        constexpr std::array<std::uint8_t, 3> context_load{0x48,0x8b,0x8d};
        constexpr std::array<std::uint8_t, 3> guard_address{0x48,0x8d,0x0d};
        constexpr std::array<std::uint8_t, 3> guard_enter{0xff,0x50,8};
        constexpr std::array<std::uint8_t, 4> guard_leave{0x48,0xff,0x60,0x10};
        if (!read.is(image + sites.core_table + 0xa0, image + 0x40198f0)
            || !read.is(image + 0x4019a34, context_load)
            || !read.is(image + 0x4019a37, sites.context_offset)
            || !relative(read, image, 0x4019a3b, 0x3fd40f0, call)
            || !relative(read, image, 0x40199ec, sites.guard, guard_address)
            || !read.is(image + 0x40199f3, guard_enter)
            || !relative(read, image, 0x4019a64, sites.guard, guard_address)
            || !read.is(image + 0x4019a8b, guard_leave)) {
            return false;
        }
    }
    return range(image, 0x13cc4000) && read.is(image + sites.consumer, consumer)
        && relative(read, image, sites.consumer_return - 5, sites.consumer, call)
        && read.is(image + sites.queue.queue_return - 12, queue_receiver)
        && read.is(image + sites.queue.queue_return - 9, sites.manager_offset)
        && relative(read, image, sites.queue.queue_return - 5, sites.queue.queue, call)
        && relative(read, image, sites.enter, sites.enter_import, lock)
        && relative(read, image, sites.leave, sites.leave_import, lock)
        && read.is(image + sites.remove, remove) && read.is(image + sites.weak, weak)
        && read.is(image + sites.owner_get, owner)
        && read.is(image + sites.scene_table + owner_slot, image + sites.owner_get);
}

bool in_nas_water_removal_window(
    std::uintptr_t image, std::uintptr_t caller, std::uintptr_t consumer, std::uintptr_t collection,
    const water_pami::Phase& phase, NativeRangeReader provider, void* context,
    const NativeNasWaterRemovalSites& sites) noexcept
{
    if (!range(image, 0x13cc4000) || caller != image + sites.consumer_return
        || !phase.Same(phase) || !range(consumer, 0x40)) {
        return false;
    }
    const Read read{provider, context};
    const auto guard = image + sites.guard;
    std::uintptr_t table = 0;
    std::int32_t recursion = 0;
    if (!read.at(guard, table) || table < image || table > image + 0x13cc4000 - 0x18
        || !read.is(table + 8, image + sites.enter) || !read.is(table + 0x10, image + sites.leave)
        || !read.is(guard + 0x18, static_cast<std::uintptr_t>(phase.thread))
        || !read.at(guard + 0x14, recursion) || recursion <= 0) {
        return false;
    }
    const auto core = collection_core(read, image, collection, phase.manager, sites);
    return core && read.is(core + sites.context_offset, consumer) && read.is(consumer + 0x38, core);
}

bool NativeNasWaterRemoval::matches(
    const Phase& phase, const water_scene_lease::Lease& source, const water_scene_graph::Owner& collection,
    NativeRangeReader provider, void* context) const
{
    const Read read{provider, context};
    return phase_.Same(phase) && api_.current(phase) && source.Scene(phase, read) == scene_
        && collection.Collection(phase, read) == collection_ && api_.eligible(scene_, collection_, phase)
        && collection_core(read, api_.image, collection_, phase.manager, *api_.sites)
        && read.is(scene_, api_.request.sceneVt)
        && read.is(api_.request.sceneVt + owner_slot, reinterpret_cast<std::uintptr_t>(api_.owner))
        && read.is(scene_ + 0x30, cell_) && read.is(cell_ + 4, std::uint8_t{1})
        && read.is(cell_ + 8, scene_ + 0x28) && read.is(scene_ + 0x3d, std::uint8_t{0});
}

bool NativeNasWaterRemoval::prepare(
    const Api& api, const Phase& phase, const water_scene_lease::Lease& source,
    const water_scene_graph::Owner& collection, NativeRangeReader provider, void* context)
{
    if (owned_ || attempted() || quarantined_ || !api.request.copy || !api.request.destroy
        || !range(api.image, 0x13cc4000) || !api.sites || api.request.sceneVt != api.image + api.sites->scene_table
        || !api.request.requestVt || !api.weak || !api.ready || !api.owner || !api.remove
        || !api.current || !api.eligible || !api.guarded || !phase.Same(phase) || !api.current(phase)) {
        return false;
    }
    const Read read{provider, context};
    const auto scene = source.Scene(phase, read);
    const auto level = collection.Collection(phase, read);
    if (!scene || !level || !collection_core(read, api.image, level, phase.manager, *api.sites)
        || !api.eligible(scene, level, phase) || !read.is(scene + 0x3c, std::uint8_t{1})
        || !read.is(api.request.sceneVt + owner_slot, reinterpret_cast<std::uintptr_t>(api.owner))
        || api.owner(reinterpret_cast<void*>(scene)) != level || !api.current(phase)
        || source.Scene(phase, read) != scene || collection.Collection(phase, read) != level) {
        return false;
    }
    const auto cell = reinterpret_cast<std::uintptr_t>(api.weak(reinterpret_cast<void*>(scene + 0x28)));
    api_ = api;
    phase_ = phase;
    scene_ = scene;
    collection_ = level;
    cell_ = cell;
    if (!range(cell, 16) || !matches(phase, source, collection, provider, context)) {
        return false;
    }

    alignas(16) std::array<std::uint8_t, 0x98> view{};
    std::memcpy(view.data(), &api.request.requestVt, 8);
    std::memcpy(view.data() + 0x18, &cell, 8);
    api_.request.copy(request_.data(), view.data());
    owned_ = true;
    if (native_bytes::value_at<std::uintptr_t>(request_, 0) == api_.request.requestVt
        && native_bytes::value_at<std::uintptr_t>(request_, 0x10) == 0
        && native_bytes::value_at<std::uintptr_t>(request_, 0x18) == cell_
        && matches(phase, source, collection, provider, context)) {
        return true;
    }
    if (!release(phase)) {
        quarantined_ = true;
    }
    return false;
}

bool NativeNasWaterRemoval::submit(
    const Phase& phase, const water_scene_lease::Lease& source, const water_scene_graph::Owner& collection,
    NativeRangeReader provider, void* context)
{
    if (!owned_ || attempted() || quarantined_ || !api_.guarded(scene_, collection_, phase)
        || !matches(phase, source, collection, provider, context)) {
        return false;
    }
    auto* scene = reinterpret_cast<void*>(scene_);
    const Read read{provider, context};
    std::uint8_t flags = 0;
    if (api_.owner(scene) != collection_ || !matches(phase, source, collection, provider, context)
        || !api_.ready(scene) || !matches(phase, source, collection, provider, context)
        || !read.at(scene_ + 0xfc, flags) || api_.owner(scene) != collection_
        || !matches(phase, source, collection, provider, context) || !api_.guarded(scene_, collection_, phase)) {
        return false;
    }

    alignas(8) std::array<std::uint8_t, 16> options{};
    std::memcpy(options.data(), &cell_, 8);
    options[8] = 1;
    options[9] = (flags & 0x40) != 0;
    attempted_.store(true, std::memory_order_release);
    // The native return does not attest owner removal or token retirement.
    api_.remove(reinterpret_cast<void*>(phase.manager), options.data(), 0, 0);
    return true;
}

bool NativeNasWaterRemoval::reset_completed(const Phase& phase) noexcept
{
    return attempted() && phase_.Same(phase) && api_.current(phase) && reset_released(phase);
}

bool NativeNasWaterRemoval::reset_released(const Phase& phase) noexcept
{
    if (owned_ || quarantined_ || (phase_.manager && !phase_.Same(phase))) return false;
    api_ = {};
    phase_ = {};
    scene_ = collection_ = cell_ = 0;
    attempted_.store(false, std::memory_order_release);
    return true;
}

bool NativeNasWaterRemoval::release(const Phase& phase)
{
    if (!owned_ || quarantined_ || !phase_.Same(phase) || !api_.current(phase)) {
        return false;
    }
    api_.request.destroy(request_.data());
    request_ = {};
    owned_ = false;
    return true;
}

}  // namespace pywel
