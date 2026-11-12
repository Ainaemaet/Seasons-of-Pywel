#pragma once

#include "native_nas_water_scene.hpp"
#include "native_water_fresh_mesh.hpp"

namespace pywel {

// One collection, an unchanged rollback template and an isolated Solid graph.
// Neither clone is submitted to the game by this stage.
class NativeNasWaterStage {
public:
    using Phase = water_pami::Phase;
    enum class State { waiting, staged, refused };

    struct Api {
        using SourceCurrent = bool (*)(std::uintptr_t, const Phase&);
        using Quiescent = bool (*)(void*);
        using Bind = void (*)(void*, const void*);

        std::uintptr_t image = 0;
        water_scene_lease::Native request{};
        water_scene_graph::Current current = nullptr;
        SourceCurrent source_current = nullptr;
        water_scene_graph::Api::Type metadata = nullptr;
        water_scene_graph::Api::Clone clone = nullptr;
        Quiescent quiescent = nullptr;
        water_fresh_mesh::Api::Change begin = nullptr, end = nullptr;
        Bind bind = nullptr;
    };

    State prepare(const Api& api, const Phase& phase, const NativeNasWaterScene& source,
                  const water_scene_lease::Lease& lease, const water_pami::Owner& donor,
                  const water_pami::Family& family, NativeRangeReader read, void* context);
    bool release(const Phase& phase, NativeRangeReader read, void* context);
    bool owned() const noexcept;

private:
    bool release_graphs(NativeRangeReader read, void* context);

    Api api_{};
    Phase phase_{};
    water_scene_graph::Owner owner_;
    water_scene_graph::Graph keeper_, solid_;
    water_fresh_mesh::Scope guard_;
    std::uintptr_t solid_mesh_ = 0;
    State state_ = State::waiting;
};

}  // namespace pywel
