#pragma once

#include "native_bytes.hpp"
#include "native_nas_water_queue.hpp"
#include "native_water_scene_graph.hpp"

#include <array>
#include <atomic>

namespace pywel {

inline constexpr std::uintptr_t nas_water_guarded_consumer_rva = 0x3df7140;
inline constexpr std::uintptr_t nas_water_guarded_consumer_return = 0x3defd8b;
inline constexpr std::uintptr_t nas_water_weak_object_rva = 0x444f00;
inline constexpr std::uintptr_t nas_water_scene_owner_rva = 0x38ed570;
inline constexpr std::uintptr_t nas_water_scene_remove_rva = 0x3e44b70;

struct NativeNasWaterRemovalSites {
    std::uint32_t consumer, consumer_return, weak, owner_get, remove;
    std::uint32_t scene_table, collection_table, core_table;
    std::uint32_t guard, enter, leave, enter_import, leave_import;
    const NativeNasWaterLayout& queue;
    std::uint32_t manager_offset = 0xf40;
    std::uint32_t context_offset = 0xf50;
};

inline constexpr NativeNasWaterRemovalSites nas_water_retained_removal{
    nas_water_guarded_consumer_rva, nas_water_guarded_consumer_return, nas_water_weak_object_rva,
    nas_water_scene_owner_rva, nas_water_scene_remove_rva,
    0x590d1b8, 0x60eaba0, 0x60ed268,
    0x719cb28, 0x1554290, 0x15542a0, 0x5597218, 0x5597220, nas_water_retained_layout,
};
inline constexpr NativeNasWaterRemovalSites nas_water_26776744_removal{
    0x3e78ec0, 0x3e71aeb, 0x422000, 0x396aa90, 0x3ec6940,
    0x598e650, 0x616c730, 0x616eeb0,
    0x7227b48, 0x1595220, 0x1595230, 0x5618218, 0x5618220, nas_water_26776744_layout,
};
// The stock consumer still uses Collection +0x58 and Context +0x38.
// Build 27031466 moved the manager and context fields in their Core.
inline constexpr NativeNasWaterRemovalSites nas_water_27031466_removal{
    0x3fdb7b0, 0x3fd42cb, 0x431220, 0x3ac76e0, 0x4029b60,
    0x5b1c038, 0x62f94f0, 0x62fbcf8,
    0x73cd0a8, 0x161d0a0, 0x161d0b0, 0x57a5218, 0x57a5220, nas_water_27031466_layout,
    0xf18, 0xf28,
};

bool matches_nas_water_removal_image(
    std::uintptr_t image, NativeRangeReader read, void* context,
    const NativeNasWaterRemovalSites& sites = nas_water_retained_removal) noexcept;

bool in_nas_water_removal_window(
    std::uintptr_t image, std::uintptr_t caller, std::uintptr_t consumer, std::uintptr_t collection,
    const water_pami::Phase& phase, NativeRangeReader read, void* context,
    const NativeNasWaterRemovalSites& sites = nas_water_retained_removal) noexcept;

class NativeNasWaterRemoval {
public:
    using Phase = water_pami::Phase;
    struct Api {
        using Weak = void* (*)(void*);
        using Ready = bool (*)(void*);
        using Owner = std::uintptr_t (*)(void*);
        using Remove = std::uintptr_t (*)(void*, const void*, std::uint8_t, std::uint8_t);
        using Target = bool (*)(std::uintptr_t, std::uintptr_t, const Phase&);

        std::uintptr_t image;
        water_scene_lease::Native request;
        Weak weak;
        Ready ready;
        Owner owner;
        Remove remove;
        water_scene_graph::Current current;
        Target eligible;
        Target guarded;
        const NativeNasWaterRemovalSites* sites = &nas_water_retained_removal;
    };

    NativeNasWaterRemoval() = default;
    NativeNasWaterRemoval(const NativeNasWaterRemoval&) = delete;
    NativeNasWaterRemoval& operator=(const NativeNasWaterRemoval&) = delete;

    // Eligible carries the host's current journal and replacement admission.
    // Guarded additionally requires the exact streaming consumer and lock.
    bool prepare(const Api& api, const Phase& phase, const water_scene_lease::Lease& source,
                 const water_scene_graph::Owner& collection, NativeRangeReader read, void* context);
    bool submit(const Phase& phase, const water_scene_lease::Lease& source,
                const water_scene_graph::Owner& collection, NativeRangeReader read, void* context);
    bool release(const Phase& phase);

    bool owned() const noexcept { return owned_; }
    bool attempted() const noexcept { return attempted_.load(std::memory_order_acquire); }
    bool quarantined() const noexcept { return quarantined_; }

private:
    friend class NativeNasWaterRetirement;
    bool reset_completed(const Phase& phase) noexcept;
    bool reset_released(const Phase& phase) noexcept;

    bool matches(const Phase& phase, const water_scene_lease::Lease& source,
                 const water_scene_graph::Owner& collection, NativeRangeReader read, void* context) const;

    alignas(16) std::array<std::uint8_t, 0x98> request_{};
    Api api_{};
    Phase phase_{};
    std::uintptr_t scene_ = 0, collection_ = 0, cell_ = 0;
    bool owned_ = false, quarantined_ = false;
    std::atomic<bool> attempted_{false};
};

}  // namespace pywel
