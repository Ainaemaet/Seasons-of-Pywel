#pragma once

#include "native_nas_water_profile.hpp"

namespace pywel {

// The constructor and non-deleting destructor use inline storage.
// Load and Ready are virtual methods on the exact prefab reference type.
struct NativeNasCurtainProfile {
    const NativeNasCurtainSceneSites& scene;
    std::uintptr_t prefab_type;
    NativeNasWaterEntry construct, destroy, load, ready, create, set_enabled;
    std::uint32_t add, add_return;
};

inline constexpr NativeNasCurtainProfile nas_curtain_26776744_profile{
    nas_curtain_26776744_scene, 0x59d8f68,
    {0x15cf100, {0x48,0x89,0x5c,0x24,0x10,0x48,0x89,0x4c,0x24,0x08,0x55,0x56,0x57,0x48,0x83,0xec}},
    {0x896c740, {0x48,0x89,0x5c,0x24,0x20,0x48,0x89,0x4c,0x24,0x08,0x57,0x48,0x83,0xec,0x20,0x48}},
    {0x15cf370, {0x48,0x89,0x5c,0x24,0x10,0x48,0x89,0x74,0x24,0x18,0x48,0x89,0x7c,0x24,0x20,0x55}},
    {0x15cfbc0, {0x48,0x8b,0x41,0x30,0x48,0x85,0xc0,0x74,0x0e,0x80,0x78,0x15,0x01,0x74,0x08,0x80}},
    {0x3ec1f90, {0x4c,0x89,0x4c,0x24,0x20,0x4c,0x89,0x44,0x24,0x18,0x48,0x89,0x54,0x24,0x10,0x48}},
    {0x422f60, {0x48,0x83,0xec,0x28,0xf6,0x41,0x1a,0x02,0x44,0x0f,0xb6,0x02,0x74,0x09,0x44,0x88}},
    0x3ec43f0, 0x3ec2721,
};
inline constexpr NativeNasCurtainProfile nas_curtain_27031466_profile{
    nas_curtain_27031466_scene, 0x5b67380,
    nas_water_relocated(nas_curtain_26776744_profile.construct, 0x1657340),
    nas_water_relocated(nas_curtain_26776744_profile.destroy, 0x8c2f890),
    nas_water_relocated(nas_curtain_26776744_profile.load, 0x16575b0),
    nas_water_relocated(nas_curtain_26776744_profile.ready, 0x1657e00),
    nas_water_relocated(nas_curtain_26776744_profile.create, 0x4024fa0),
    nas_water_relocated(nas_curtain_26776744_profile.set_enabled, 0x432080),
    0x4027400, 0x4025731,
};

inline bool matches_nas_curtain_prefab(
    std::uintptr_t image, NativeRangeReader read, void* context,
    const NativeNasCurtainProfile& sites = nas_curtain_26776744_profile) noexcept
{
    const auto slot_matches = [&](std::uintptr_t offset, std::uintptr_t target) {
        std::array<std::uint8_t, sizeof(std::uintptr_t)> data{};
        return read(context, image + sites.prefab_type + offset, data) == data.size()
            && native_bytes::value_at<std::uintptr_t>(data, 0) == image + target;
    };
    return read && image && matches_nas_water_entry(image, sites.construct, read, context)
        && matches_nas_water_entry(image, sites.destroy, read, context)
        && matches_nas_water_entry(image, sites.load, read, context)
        && matches_nas_water_entry(image, sites.ready, read, context)
        && slot_matches(0x2a8, sites.ready.rva)
        && slot_matches(0x2c0, sites.load.rva);
}

inline constexpr std::array nas_curtain_prefab_names{
    "pywel/waterfalls/nas/flowing_df8b571713cb4004.prefab",
    "pywel/waterfalls/nas/frozen_e0b61a0b6af64293.prefab",
};
inline constexpr std::array<std::string_view, 2> nas_curtain_effect_references{
    "pywel/waterfalls/nas/flowing_df8b571713cb4004.action.effect",
    "pywel/waterfalls/nas/frozen_e0b61a0b6af64293.action.effect",
};

// The host supplies the admitted World and queue before constructing and
// releasing the reference. The returned readiness still belongs to the
// prefab resource, separate from an active effect instance.
class NativeNasCurtainPrefab {
public:
    using Phase = water_pami::Phase;
    using Action = water_pami::Action;
    struct Api {
        water_pami::Api::PathCtor path = nullptr;
        water_pami::Api::PathDtor release_path = nullptr;
        void* (*construct)(void*, const void*) = nullptr;
        void (*destroy)(void*) = nullptr;
        void (*load)(void*, const void*, std::uint8_t) = nullptr;
        bool (*ready)(const void*) = nullptr;
        bool (*admit)(Action, const Phase&) = nullptr;
        std::uintptr_t type = 0;
    };

    NativeNasCurtainPrefab() = default;
    NativeNasCurtainPrefab(const NativeNasCurtainPrefab&) = delete;
    NativeNasCurtainPrefab& operator=(const NativeNasCurtainPrefab&) = delete;

    bool prepare(const Api& api, const Phase& phase, bool frozen)
    {
        if (api_.destroy) return phase_.Same(phase) && frozen_ == frozen;
        if (!api.path || !api.release_path || !api.construct || !api.destroy || !api.load
            || !api.ready || !api.admit || !api.type || !phase.Same(phase) || !api.admit(Action::Construct, phase))
            return false;
        std::uintptr_t path = 0;
        api.path(&path, nas_curtain_prefab_names[static_cast<std::size_t>(frozen)], 1);
        if (!path) return false;
        if (!api.admit(Action::Construct, phase)) {
            api.release_path(&path);
            return false;
        }
        api.construct(reference_.data(), &path);
        api.release_path(&path);
        api_ = api;
        phase_ = phase;
        frozen_ = frozen;
        if (type() != api_.type) {
            release(phase);
            return false;
        }
        return true;
    }

    bool advance(const Phase& phase)
    {
        if (!api_.destroy || !phase_.Same(phase) || type() != api_.type || !api_.admit(Action::Inspect, phase))
            return false;
        if (api_.ready(reference_.data()) && api_.admit(Action::Inspect, phase)) return true;
        if (!requested_ && api_.admit(Action::Load, phase)) {
            requested_ = true;
            alignas(16) const std::array<std::uint8_t, 0x48> empty_delegate{};
            api_.load(reference_.data(), empty_delegate.data(), 0);
        }
        return false;
    }

    // The prospective caller still has to qualify its source scene,
    // Add routing and collection before submitting this loaded asset.
    void* borrow_ready(const Phase& phase, bool frozen, std::uintptr_t expected_type)
    {
        return api_.destroy && phase_.Same(phase) && frozen_ == frozen
            && api_.type == expected_type && type() == api_.type
            && api_.admit(Action::Inspect, phase) && api_.ready(reference_.data())
            && api_.admit(Action::Inspect, phase) ? reference_.data() : nullptr;
    }

    bool release(const Phase& phase)
    {
        if (!api_.destroy) return true;
        if (!phase_.Same(phase) || !api_.admit(Action::Release, phase)) return false;
        api_.destroy(reference_.data());
        api_ = {};
        phase_ = {};
        reference_ = {};
        requested_ = false;
        return true;
    }

private:
    std::uintptr_t type() const noexcept { return native_bytes::value_at<std::uintptr_t>(reference_, 0); }
    alignas(16) std::array<std::uint8_t, 0x70> reference_{};
    Api api_{};
    Phase phase_{};
    bool requested_ = false, frozen_ = false;
};

}  // namespace pywel
