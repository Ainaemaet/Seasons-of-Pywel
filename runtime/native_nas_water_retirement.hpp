#pragma once

#include "native_nas_water_removal.hpp"
#include "native_water_retirement_journal.hpp"

namespace pywel {

inline constexpr std::uintptr_t nas_water_owner_remove_rva = 0x3de6500;
inline constexpr std::uintptr_t nas_water_destroy_rva = 0x45374f0;
inline constexpr std::uintptr_t nas_water_cold_cleanup_rva = 0x109128c0;
inline constexpr std::uintptr_t nas_water_summer_cleanup_rva = 0x109991f0;
inline constexpr std::size_t nas_water_retirement_token_limit = 4096;

bool matches_nas_water_retirement_image(std::uintptr_t image, NativeRangeReader read, void* context) noexcept;

bool copy_nas_water_destroy_tokens(
    std::uintptr_t from, std::span<std::uint64_t> out, NativeRangeReader read, void* context) noexcept;

class NativeNasWaterRetirement {
public:
    using Context = water_retirement::Context;
    using Result = water_retirement::NativeResult;
    using Original = Result (*)(void*);
    enum class Origin { none, requested, native };

    struct Api {
        NativeNasWaterRemoval::Api removal;
        water_retirement::Api journal;
    };

    bool prepare(const Api& api, const Context& context, const water_scene_lease::Lease& source,
                 const water_scene_graph::Owner& collection, NativeRangeReader read, void* opaque);
    bool submit(const Context& context, const water_scene_lease::Lease& source,
                const water_scene_graph::Owner& collection, NativeRangeReader read, void* opaque);

    bool tracking() const noexcept { return tracked_scene_.load(std::memory_order_acquire) != 0; }
    bool tracks(std::uintptr_t scene) const noexcept;
    bool attempted() const noexcept { return removal_.attempted(); }
    Origin origin() const noexcept { return origin_.load(std::memory_order_acquire); }

    Result forward_owner(const Context& context, std::uintptr_t collection, std::uintptr_t scene,
                         Original original, void* opaque);
    static bool observing_cleanup() noexcept;
    static void collect_cleanup(const Context& context, std::uintptr_t attachment, std::uintptr_t return_rva);
    void destroyed(const Context& before, const Context& after, std::uintptr_t receiver,
                   std::span<const std::uint64_t> tokens);

    water_retirement::Snapshot status() const { return journal_.Status(); }
    bool complete(const Context& context) const { return journal_.Complete(context); }
    bool finish(const Context& context);
    bool release_before_shutdown(const Context& context);

private:
    NativeNasWaterRemoval removal_;
    water_retirement::Journal journal_;
    std::atomic<std::uintptr_t> tracked_scene_{0};
    std::atomic<Origin> origin_{Origin::none};
};

}  // namespace pywel
