#pragma once

#include "native_nas_water_removal.hpp"
#include "native_water_retirement_journal.hpp"

#include <array>

namespace pywel {

inline constexpr std::uintptr_t nas_water_owner_remove_rva = 0x3de6500;
inline constexpr std::uintptr_t nas_water_destroy_rva = 0x45374f0;
inline constexpr std::uintptr_t nas_water_cold_cleanup_rva = 0x109128c0;
inline constexpr std::uintptr_t nas_water_summer_cleanup_rva = 0x109991f0;
inline constexpr std::size_t nas_water_retirement_token_limit = 4096;

struct NativeNasWaterRetirementSites {
    std::uintptr_t owner_remove, destroy, destroy_world_slot;
    std::uintptr_t cold_table, summer_table;
    std::uintptr_t cold_entry, summer_entry, cold_body, summer_body, cleanup_return;
    std::array<std::uint8_t, 16> cold_prefix, summer_prefix;
    std::uint16_t cleanup_slot = 0x3b8;
};

inline constexpr NativeNasWaterRetirementSites nas_water_retained_retirement{
    nas_water_owner_remove_rva, nas_water_destroy_rva, 0,
    water_cold_tokens::ColdVtableRva, water_cold_tokens::SummerVtableRva,
    0x3a04150, 0x3a30ff0, nas_water_cold_cleanup_rva, nas_water_summer_cleanup_rva,
    water_cold_tokens::CleanupCallerRva,
    {0x40,0x53,0x48,0x83,0xec,0x40,0x49,0x89,0xc9,0x48,0x8d,0x44,0x24,0x30,0x48,0x89},
    {0x48,0x89,0x5c,0x24,0x08,0x48,0x89,0x6c,0x24,0x10,0x48,0x89,0x74,0x24,0x18,0x57},
};

// The pinned 26776744 Mesh selector installs these exact Cold and Summer
// types. Both cleanup methods preserve the retained token layout.
inline constexpr NativeNasWaterRetirementSites nas_water_26776744_retirement{
    0x3e68240, 0x45b84c0, 0x6160d10, 0x61161f0, 0x6116ef8,
    0x3a82650, 0x3aaf510, 0x1093e400, 0x109e26c0, 0x3a63ea4,
    {0x40,0x53,0x48,0x83,0xec,0x40,0x49,0x89,0xc9,0x44,0x8b,0x05,0x18,0x04,0xf5,0xfe},
    {0x48,0x89,0x5c,0x24,0x18,0x55,0x56,0x57,0x48,0x81,0xec,0x30,0x01,0x00,0x00,0x48},
};

// The 2.06 attachment dispatcher uses +0x3d8 for release. Both +0x3b8
// slots now query token status. The Cold and Summer token layouts are unchanged.
inline constexpr NativeNasWaterRetirementSites nas_water_27031466_retirement{
    0x3fca0e0, 0x4727260, 0x62ede78, 0x62a3840, 0x62a2370,
    0x3be1240, 0x3c0e6f0, 0x11119be0, 0x111ab280, 0x3bc2844,
    {0x40,0x53,0x48,0x83,0xec,0x40,0x49,0x89,0xc9,0x48,0x8d,0x44,0x24,0x30,0x48,0x89},
    {0x48,0x89,0x5c,0x24,0x18,0x55,0x56,0x57,0x48,0x81,0xec,0x30,0x1,0x0,0x0,0x48},
    0x3d8,
};

bool matches_nas_water_retirement_image(
    std::uintptr_t image, NativeRangeReader read, void* context,
    const NativeNasWaterRetirementSites& sites = nas_water_retained_retirement) noexcept;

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
        const NativeNasWaterRetirementSites* sites = &nas_water_retained_retirement;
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
    friend class NativeNasWaterStage;
    bool reset_requested_completion(const Context& context);

    NativeNasWaterRemoval removal_;
    water_retirement::Journal journal_;
    std::atomic<std::uintptr_t> tracked_scene_{0};
    std::atomic<std::uintptr_t> cleanup_return_{0};
    std::atomic<Origin> origin_{Origin::none};
};

}  // namespace pywel
