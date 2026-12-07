#include "native_nas_water_retirement.hpp"

#include <array>

namespace pywel {
namespace {

constexpr std::uintptr_t limit = 0x00007fffffff0000;

bool range(std::uintptr_t address, std::size_t size) noexcept
{
    return address >= 0x10000 && size && size <= limit && address <= limit - size;
}

struct Read {
    NativeRangeReader provider;
    void* opaque;

    bool operator()(void* output, std::uintptr_t address, std::size_t size) const noexcept
    {
        return provider && range(address, size)
            && provider(opaque, address, {static_cast<std::uint8_t*>(output), size}) == size;
    }

    template<class T> bool matches(std::uintptr_t address, const T& expected) const noexcept
    {
        T value{};
        return (*this)(&value, address, sizeof(value)) && value == expected;
    }
};

struct CleanupScope {
    water_retirement::Journal& journal;
    water_retirement::Scope scope;
    std::uintptr_t caller;
    CleanupScope* previous;
};

thread_local CleanupScope* active_cleanup = nullptr;

struct CleanupScopeGuard {
    explicit CleanupScopeGuard(CleanupScope& next) noexcept { active_cleanup = &next; }
    ~CleanupScopeGuard() { active_cleanup = active_cleanup->previous; }
};

}  // namespace

bool matches_nas_water_retirement_image(
    std::uintptr_t image, NativeRangeReader provider, void* opaque,
    const NativeNasWaterRetirementSites& sites) noexcept
{
    const Read read{provider, opaque};
    constexpr std::array<std::uint8_t, 16> owner_remove{
        0x48,0x89,0x5c,0x24,0x18,0x48,0x89,0x54,0x24,0x10,0x48,0x89,0x4c,0x24,8,0x55,
    };
    constexpr std::array<std::uint8_t, 16> destroy{
        0x44,0x89,0x4c,0x24,0x20,0x44,0x89,0x44,0x24,0x18,0x48,0x89,0x54,0x24,0x10,0x48,
    };
    const std::array<std::uint8_t, 6> cleanup_call{
        0xff, 0x90, static_cast<std::uint8_t>(sites.cleanup_slot),
        static_cast<std::uint8_t>(sites.cleanup_slot >> 8), 0, 0,
    };
    const auto jump = [](std::uintptr_t entry, std::uintptr_t body) {
        const auto relative = static_cast<std::uint32_t>(body - entry - 5);
        return std::array<std::uint8_t, 5>{0xe9, static_cast<std::uint8_t>(relative),
            static_cast<std::uint8_t>(relative >> 8), static_cast<std::uint8_t>(relative >> 16),
            static_cast<std::uint8_t>(relative >> 24)};
    };
    return range(image, 0x13cc4000)
        && read.matches(image + sites.owner_remove, owner_remove)
        && read.matches(image + sites.destroy, destroy)
        && (!sites.destroy_world_slot || read.matches(image + sites.destroy_world_slot, image + sites.destroy))
        && read.matches(image + sites.cold_body, sites.cold_prefix)
        && read.matches(image + sites.summer_body, sites.summer_prefix)
        && read.matches(image + sites.cleanup_return - cleanup_call.size(), cleanup_call)
        && read.matches(image + sites.cold_table + sites.cleanup_slot, image + sites.cold_entry)
        && read.matches(image + sites.summer_table + sites.cleanup_slot, image + sites.summer_entry)
        && read.matches(image + sites.cold_entry, jump(sites.cold_entry, sites.cold_body))
        && read.matches(image + sites.summer_entry, jump(sites.summer_entry, sites.summer_body));
}

bool copy_nas_water_destroy_tokens(
    std::uintptr_t from, std::span<std::uint64_t> out, NativeRangeReader provider, void* opaque) noexcept
{
    if (out.empty() || out.size() > nas_water_retirement_token_limit || !range(from, out.size_bytes())) {
        return false;
    }
    const Read read{provider, opaque};
    while (!out.empty()) {
        const auto chunk = out.first((std::min)(out.size(), std::size_t{512}));
        if (!read(chunk.data(), from, chunk.size_bytes())) {
            return false;
        }
        from += chunk.size_bytes();
        out = out.subspan(chunk.size());
    }
    return true;
}

bool NativeNasWaterRetirement::prepare(
    const Api& api, const Context& context, const water_scene_lease::Lease& source,
    const water_scene_graph::Owner& collection, NativeRangeReader provider, void* opaque)
{
    if (!api.sites) return false;
    const auto& sites = *api.sites;
    if (origin() != Origin::none || removal_.attempted() || !context.phase.Same(context.phase)
        || context.observerThread != context.phase.thread || context.epoch != context.phase.generation
        || api.journal.coldLayout != water_cold_tokens::Layout::SingleToken20405
        || api.journal.cleanupCallerRva != sites.cleanup_return
        || api.journal.coldVt != api.removal.image + sites.cold_table
        || api.journal.summerVt != api.removal.image + sites.summer_table) {
        return false;
    }
    const Read read{provider, opaque};
    const auto scene = source.Scene(context.phase, read);
    const auto level = collection.Collection(context.phase, read);
    if (!scene || !level || !api.journal.current) {
        return false;
    }

    if (!tracks(scene)) {
        if (tracked_scene_.load(std::memory_order_acquire)) {
            return false;
        }
        const water_retirement::Lineage lineage{context, scene, level, scene};
        constexpr water_retirement::Limits limits{nas_water_retirement_token_limit, nas_water_retirement_token_limit, 1024, {}};
        water_scene_walk::Graph graph;
        if (!api.journal.current(lineage, context)
            || !water_scene_walk::Inspect(scene, api.journal.sceneVt, api.journal.meshVt, false, read, graph,
                                         limits.graph, api.journal.sceneLayout)
            || !journal_.Arm(api.journal, lineage, graph, limits)) {
            return false;
        }
        cleanup_return_.store(sites.cleanup_return, std::memory_order_relaxed);
        tracked_scene_.store(scene, std::memory_order_release);
    } else if (cleanup_return_.load(std::memory_order_relaxed) != sites.cleanup_return) {
        return false;
    }
    return removal_.owned() || removal_.prepare(api.removal, context.phase, source, collection, provider, opaque);
}

bool NativeNasWaterRetirement::submit(
    const Context& context, const water_scene_lease::Lease& source, const water_scene_graph::Owner& collection,
    NativeRangeReader provider, void* opaque)
{
    if (origin() != Origin::none || context.observerThread != context.phase.thread) {
        return false;
    }
    const auto journal = status();
    return journal.armed && !journal.failed && !journal.inOwner && !journal.terminal
        && removal_.submit(context.phase, source, collection, provider, opaque);
}

bool NativeNasWaterRetirement::tracks(std::uintptr_t scene) const noexcept
{
    return scene && tracked_scene_.load(std::memory_order_acquire) == scene;
}

NativeNasWaterRetirement::Result NativeNasWaterRetirement::forward_owner(
    const Context& context, std::uintptr_t collection, std::uintptr_t scene, Original original, void* opaque)
{
    if (!tracks(scene)) {
        return original(opaque);
    }
    return journal_.ForwardOwner(context, collection, scene, [&](const water_retirement::Scope& scope) {
        if (!scope) {
            return original(opaque);
        }
        origin_.store(removal_.attempted() ? Origin::requested : Origin::native, std::memory_order_release);
        CleanupScope nested{journal_, scope, cleanup_return_.load(std::memory_order_relaxed), active_cleanup};
        const CleanupScopeGuard guard(nested);
        return original(opaque);
    });
}

bool NativeNasWaterRetirement::observing_cleanup() noexcept
{
    return active_cleanup != nullptr;
}

void NativeNasWaterRetirement::collect_cleanup(
    const Context& context, std::uintptr_t attachment, std::uintptr_t return_rva)
{
    for (auto* entry = active_cleanup; entry; entry = entry->previous) {
        if (return_rva != entry->caller) {
            continue;
        }
        try {
            if (entry->journal.Contains(entry->scope, attachment)) {
                entry->journal.Collect(entry->scope, context, attachment, return_rva);
            }
        } catch (...) {
            entry->journal.Abort(context.world, context.epoch);
        }
    }
}

void NativeNasWaterRetirement::destroyed(
    const Context& before, const Context& after, std::uintptr_t receiver, std::span<const std::uint64_t> tokens)
{
    if (receiver == after.world && before.Same(after) && before.observerThread
        && before.observerThread == after.observerThread && tokens.size() <= nas_water_retirement_token_limit) {
        journal_.DestroyBatch(receiver, after.epoch, tokens.data(), tokens.size());
    }
}

bool NativeNasWaterRetirement::finish(const Context& context)
{
    if (!complete(context) || (removal_.owned() && !removal_.release(context.phase)) || !journal_.Reset(context)) {
        return false;
    }
    tracked_scene_.store(0, std::memory_order_release);
    return true;
}

bool NativeNasWaterRetirement::reset_requested_completion(const Context& context)
{
    const auto status = journal_.Status();
    if (tracking() || status.armed || status.inOwner || origin() != Origin::requested
        || !removal_.reset_completed(context.phase)) {
        return false;
    }
    cleanup_return_.store(0, std::memory_order_relaxed);
    origin_.store(Origin::none, std::memory_order_release);
    return true;
}

bool NativeNasWaterRetirement::release_before_shutdown(const Context& context)
{
    // The host has closed publication and drained all plugin observers.
    // Native World teardown owns the registered attachments from here.
    if (removal_.quarantined() || (removal_.owned() && !removal_.release(context.phase))) {
        return false;
    }
    if (!journal_.DiscardDrained(context) || !removal_.reset_released(context.phase)) return false;
    tracked_scene_.store(0, std::memory_order_release);
    cleanup_return_.store(0, std::memory_order_relaxed);
    origin_.store(Origin::none, std::memory_order_release);
    return true;
}

}  // namespace pywel
