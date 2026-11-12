#pragma once

#include "native_bytes.hpp"
#include "native_water_scene_graph.hpp"

#include <array>
#include <atomic>

namespace pywel {

inline constexpr std::uintptr_t nas_water_guarded_consumer_rva = 0x3df7140;
inline constexpr std::uintptr_t nas_water_guarded_consumer_return = 0x3defd8b;
inline constexpr std::uintptr_t nas_water_weak_object_rva = 0x444f00;
inline constexpr std::uintptr_t nas_water_scene_owner_rva = 0x38ed570;
inline constexpr std::uintptr_t nas_water_scene_remove_rva = 0x3e44b70;

bool matches_nas_water_removal_image(std::uintptr_t image, NativeRangeReader read, void* context) noexcept;

bool in_nas_water_removal_window(
    std::uintptr_t image, std::uintptr_t caller, std::uintptr_t consumer, std::uintptr_t collection,
    const water_pami::Phase& phase, NativeRangeReader read, void* context) noexcept;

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
