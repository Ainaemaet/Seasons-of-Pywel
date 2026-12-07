#pragma once

#include "native_nas_curtain_prefab.hpp"

namespace pywel {

bool matches_nas_curtain_creation(
    std::uintptr_t image, NativeRangeReader read, void* context,
    const NativeNasCurtainProfile& sites = nas_curtain_26776744_profile) noexcept;

// One synchronous prefab Create owns one private Add and retains its Scene.
// The caller keeps the source lease until submission returns, and leaves the
// stock effect alone while the new effect is still becoming ready.
class NativeNasCurtainCreation {
public:
    using Phase = water_pami::Phase;
    using Forwarding = NativeNasWaterRegistration::Forwarding;
    using Create = std::uintptr_t (*)(void*, void*, const void*, const void*, void*,
                                      const float*, std::uint8_t, std::uint8_t, std::uint8_t);
    using SourceCurrent = bool (*)(std::uintptr_t, const Phase&);
    struct Api {
        std::uintptr_t image = 0;
        water_scene_graph::OwnerApi owner{};
        SourceCurrent source_current = nullptr;
        Create create = nullptr;
        const NativeNasCurtainProfile* sites = &nas_curtain_26776744_profile;
    };
    struct Result {
        std::uintptr_t scene, effect, collection;
    };

    bool submit(const Api& api, const Phase& phase, const NativeNasCurtainScene& source,
                const water_scene_lease::Lease& source_lease, NativeNasCurtainPrefab& prefab,
                bool frozen, NativeRangeReader read, void* context);

    // A failed preflight can be retried only after all temporary references
    // are gone. Once Create runs, retain the slot for qualified teardown.
    bool can_discard_unstarted() const noexcept
    {
        return !attempted_ && !owner_.Owned() && !owner_.Quarantined() && !target_.Owned();
    }

    static bool dispatch(const Forwarding& native, std::uintptr_t caller, void* manager, void* request,
                         NativeRangeReader read, void* context);
    std::optional<Result> active_scene(const Phase& phase, NativeRangeReader read, void* context) const;
    // Only a typed, already retired Scene with its native owner severed can
    // recycle during the current World. Other cases retain the drain route.
    bool release_after_streaming(const Phase& phase, NativeRangeReader read, void* context);
    bool release_before_world(const Phase& phase, water_scene_graph::Current draining);

private:
    bool source_current(NativeRangeReader read, void* context) const;
    static bool add_current(const NativeNasWaterRegistration::Target& target);
    bool route(const Forwarding& native, std::uintptr_t caller, void* manager, void* request,
               NativeRangeReader read, void* context);
    inline static thread_local NativeNasCurtainCreation* submitting_ = nullptr;
    Api api_{};
    Phase phase_{};
    const water_scene_lease::Lease* source_lease_ = nullptr;
    std::uintptr_t source_ = 0, scene_ = 0, effect_ = 0, collection_ = 0;
    bool frozen_ = false, attempted_ = false, seen_add_ = false;
    bool registered_ = false, accepted_ = false;
    bool streamed_target_released_ = false;
    NativeRangeReader read_ = nullptr;
    void* context_ = nullptr;
    water_scene_graph::Owner owner_;
    water_scene_lease::Lease target_;
    NativeNasWaterRegistration registration_;
};

}  // namespace pywel
