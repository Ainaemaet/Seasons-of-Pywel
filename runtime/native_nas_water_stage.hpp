#pragma once

#include "native_nas_water_collision.hpp"
#include "native_nas_water_registration.hpp"
#include "native_nas_water_retirement.hpp"
#include "native_water_fresh_mesh.hpp"
#include "native_water_scene_walk.hpp"

#include <string>

namespace pywel {

// One collection and a pristine keeper for the isolated ice and liquid graphs.
// Submission requires the separately qualified internal create route.
class NativeNasWaterStage {
public:
    using Phase = water_pami::Phase;
    enum class State { waiting, staged, refused };

    struct Api {
        using SourceCurrent = bool (*)(std::uintptr_t, const Phase&);
        using Quiescent = bool (*)(void*);
        using Bind = void (*)(void*, const void*);
        using GetTransform = void* (*)(void*, void*);

        std::uintptr_t image = 0;
        water_scene_lease::Native request{};
        water_scene_graph::Current current = nullptr;
        SourceCurrent source_current = nullptr;
        water_scene_graph::Api::Type metadata = nullptr;
        water_scene_graph::Api::Clone clone = nullptr;
        Quiescent quiescent = nullptr;
        water_fresh_mesh::Api::Change begin = nullptr, end = nullptr;
        Bind bind = nullptr;
        water_scene_graph::Api::CreateInternal create = nullptr;
        water_scene_graph::Api::Uuid uuid = nullptr;
        GetTransform get_transform = nullptr;
        std::uint32_t registration_add_return = nas_water_add_return;
        NativeNasWaterSceneTypes types = nas_water_retained_scene_types;
    };

    struct Resident {
        IceCover cover = IceCover::open;
        std::string_view parent_path;
        NativeNasWaterResourcePair resources;
    };

    State prepare(const Api& api, const Phase& phase, const NativeNasWaterScene& source,
                  const water_scene_lease::Lease& lease, const water_pami::Owner& donor,
                  const water_pami::Family& family, NativeRangeReader read, void* context,
                  const Resident* resident = nullptr);
    bool submit(const Phase& phase, const water_pami::Family& family, NativeRangeReader read, void* context);
    NativeNasWaterCollisionEvidence ice_readiness(
        const Phase& phase, const water_pami::Owner& donor, const water_pami::Family& family,
        NativeRangeReader read, void* context) const;
    bool prepare_original_retirement(
        const NativeNasWaterRetirement::Api& api, const NativeNasWaterRetirement::Context& context,
        const water_scene_lease::Lease& source, const water_pami::Owner& donor, const water_pami::Family& family,
        NativeRangeReader read, void* opaque);
    bool submit_original_retirement(
        const NativeNasWaterRetirement::Context& context, const water_scene_lease::Lease& source,
        const water_pami::Owner& donor, const water_pami::Family& family, NativeRangeReader read, void* opaque);
    bool finish_original_retirement(const NativeNasWaterRetirement::Context& context);
    // Promote the verified replacement to the next source. The caller owns the
    // new lease and must release it on the native queue or at pre-World drain.
    bool adopt_replacement(const NativeNasWaterRetirement::Context& context,
        const water_pami::Owner& donor, const water_pami::Family& family,
        water_scene_lease::Lease& destination, NativeNasWaterScene& adopted, Resident& identity,
        NativeRangeReader read, void* opaque);
    bool prepare_liquid(const Phase& phase, NativeRangeReader read, void* context);
    bool submit_liquid(const Phase& phase, NativeRangeReader read, void* context);
    NativeNasWaterCollisionEvidence liquid_readiness(const Phase& phase, NativeRangeReader read, void* context) const;
    bool prepare_solid_retirement(
        const NativeNasWaterRetirement::Api& api, const NativeNasWaterRetirement::Context& context,
        NativeRangeReader read, void* opaque);
    bool submit_solid_retirement(
        const NativeNasWaterRetirement::Context& context, NativeRangeReader read, void* opaque);
    bool discard_detached_solid(
        const Phase& phase, const water_scene_lease::Lease& source, NativeRangeReader read, void* opaque);
    bool prepare_solid_rollback(
        const NativeNasWaterRetirement::Api& api, const NativeNasWaterRetirement::Context& context,
        const water_scene_lease::Lease& source, NativeRangeReader read, void* opaque);
    bool submit_solid_rollback(
        const NativeNasWaterRetirement::Context& context, const water_scene_lease::Lease& source,
        NativeRangeReader read, void* opaque);
    bool finish_solid_retirement(const NativeNasWaterRetirement::Context& context);
    bool rearm_resident_after_rollback(const NativeNasWaterRetirement::Context& context,
        const water_scene_lease::Lease& source, NativeRangeReader read, void* opaque);
    NativeNasWaterRegistration& registration() noexcept { return registration_; }
    NativeNasWaterRegistration& liquid_registration() noexcept { return liquid_registration_; }
    NativeNasWaterRetirement& original_retirement() noexcept { return original_retirement_; }
    NativeNasWaterRetirement& solid_retirement() noexcept { return solid_retirement_; }
    const std::optional<NativeNasWaterBaselineEvidence>& baseline() const noexcept { return baseline_; }
    water_scene_graph::Owner::Observation observe_collection(
        const Phase& phase, NativeRangeReader read, void* context) const noexcept;
    bool release(const Phase& phase, NativeRangeReader read, void* context);
    bool release_unselected_graph(const Phase& phase, std::optional<IceCover> requested,
                                  NativeRangeReader read, void* context);
    bool release_before_shutdown(
        const NativeNasWaterRetirement::Context& context, water_scene_graph::Current pre_world,
        NativeRangeReader read, void* opaque);
    bool owned() const noexcept;
    int ice_mode() const noexcept { return ice_mode_; }

private:
    NativeNasWaterCollisionEvidence original_readiness(
        const Phase& phase, const water_scene_lease::Lease& source, NativeRangeReader read, void* opaque) const;
    bool release_graphs(NativeRangeReader read, void* context);
    void clear_stage();

    Api api_{};
    Phase phase_{};
    water_scene_graph::Owner owner_;
    water_scene_graph::Graph keeper_, solid_, liquid_;
    water_fresh_mesh::Scope guard_;
    NativeNasWaterRegistration registration_, liquid_registration_;
    NativeNasWaterRetirement original_retirement_, solid_retirement_;
    NativeNasWaterScene original_{};
    NativeNasWaterResourcePair original_binding_{};
    std::optional<NativeNasWaterBaselineEvidence> baseline_;
    std::optional<IceCover> resident_cover_;
    std::string resident_path_;
    water_scene_walk::Graph keeper_members_, solid_members_, liquid_members_;
    water_pami::Evidence solid_binding_{};
    std::uintptr_t solid_mesh_ = 0, liquid_mesh_ = 0;
    bool original_retired_ = false, liquid_prepare_attempted_ = false, liquid_prepared_ = false, solid_retired_ = false;
    State state_ = State::waiting;
    int ice_mode_ = -1;
};

}  // namespace pywel
