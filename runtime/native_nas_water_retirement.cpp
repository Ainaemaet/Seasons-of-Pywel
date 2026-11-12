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
    CleanupScope* previous;
};

thread_local CleanupScope* active_cleanup = nullptr;

struct CleanupScopeGuard {
    explicit CleanupScopeGuard(CleanupScope& next) noexcept { active_cleanup = &next; }
    ~CleanupScopeGuard() { active_cleanup = active_cleanup->previous; }
};

}  // namespace

bool matches_nas_water_retirement_image(std::uintptr_t image, NativeRangeReader provider, void* opaque) noexcept
{
    const Read read{provider, opaque};
    constexpr std::array<std::uint8_t, 16> owner_remove{
        0x48,0x89,0x5c,0x24,0x18,0x48,0x89,0x54,0x24,0x10,0x48,0x89,0x4c,0x24,8,0x55,
    };
    constexpr std::array<std::uint8_t, 16> destroy{
        0x44,0x89,0x4c,0x24,0x20,0x44,0x89,0x44,0x24,0x18,0x48,0x89,0x54,0x24,0x10,0x48,
    };
    constexpr std::array<std::uint8_t, 16> cold{
        0x40,0x53,0x48,0x83,0xec,0x40,0x49,0x89,0xc9,0x48,0x8d,0x44,0x24,0x30,0x48,0x89,
    };
    constexpr std::array<std::uint8_t, 16> summer{
        0x48,0x89,0x5c,0x24,8,0x48,0x89,0x6c,0x24,0x10,0x48,0x89,0x74,0x24,0x18,0x57,
    };
    constexpr std::array<std::uint8_t, 6> cleanup_call{0xff,0x90,0xb8,3,0,0};
    constexpr std::array<std::uint8_t, 5> cold_jump{0xe9,0x6b,0xe7,0xf0,0x0c};
    constexpr std::array<std::uint8_t, 5> summer_jump{0xe9,0xfb,0x81,0xf6,0x0c};
    return range(image, 0x13cc4000)
        && read.matches(image + nas_water_owner_remove_rva, owner_remove)
        && read.matches(image + nas_water_destroy_rva, destroy)
        && read.matches(image + nas_water_cold_cleanup_rva, cold)
        && read.matches(image + nas_water_summer_cleanup_rva, summer)
        && read.matches(image + water_cold_tokens::CleanupCallerRva - cleanup_call.size(), cleanup_call)
        && read.matches(image + water_cold_tokens::ColdVtableRva + 0x3b8, image + 0x3a04150)
        && read.matches(image + water_cold_tokens::SummerVtableRva + 0x3b8, image + 0x3a30ff0)
        && read.matches(image + 0x3a04150, cold_jump) && read.matches(image + 0x3a30ff0, summer_jump);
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
    if (origin() != Origin::none || removal_.attempted() || !context.phase.Same(context.phase)
        || context.observerThread != context.phase.thread || context.epoch != context.phase.generation
        || api.journal.coldLayout != water_cold_tokens::Layout::SingleToken20405
        || api.journal.cleanupCallerRva != water_cold_tokens::CleanupCallerRva) {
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
            || !water_scene_walk::Inspect(scene, api.journal.sceneVt, api.journal.meshVt, false, read, graph, limits.graph)
            || !journal_.Arm(api.journal, lineage, graph, limits)) {
            return false;
        }
        tracked_scene_.store(scene, std::memory_order_release);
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
        CleanupScope nested{journal_, scope, active_cleanup};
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
    if (return_rva != water_cold_tokens::CleanupCallerRva) {
        return;
    }
    for (auto* entry = active_cleanup; entry; entry = entry->previous) {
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

bool NativeNasWaterRetirement::release_before_shutdown(const Context& context)
{
    // The host has closed publication and drained all plugin observers.
    // Native World teardown owns the registered attachments from here.
    if (removal_.quarantined() || (removal_.owned() && !removal_.release(context.phase))) {
        return false;
    }
    if (tracking()) {
        journal_.Abort(context.world, context.epoch);
        tracked_scene_.store(0, std::memory_order_release);
    }
    return true;
}

}  // namespace pywel
