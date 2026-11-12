#pragma once

#include "native_bytes.hpp"
#include "native_water_scene_graph.hpp"

#include <optional>
#include <string_view>

namespace pywel {

inline constexpr char nas_water_original_path[] = "leveldata/hda/hda_55a3878b7a6f005440.pami";

struct NativeNasWaterScene {
    std::uintptr_t scene;
    std::uintptr_t mesh;
    water_scene_graph::TiledTransform transform;
};

std::optional<NativeNasWaterScene> inspect_nas_water_scene(
    std::uintptr_t image, std::uintptr_t scene, NativeRangeReader read, void* context) noexcept;

bool matches_nas_water_mesh_reference(
    std::uintptr_t image, std::uintptr_t mesh, std::string_view path,
    NativeRangeReader read, void* context) noexcept;

// Calls are serialized by the host. Capture runs inside the native initializer
// while its caller still owns the Scene. Ready and release require the host's
// current main-queue/drain authority for the same manager and generation.
class NativeNasWaterSceneCapture {
public:
    enum class State { empty, waiting_for_owner, ready, invalidated };

    bool capture(const water_pami::Phase& main, std::uint32_t initializer_thread,
                 std::uintptr_t image, std::uintptr_t scene, const water_scene_lease::Native& native,
                 NativeRangeReader read, void* context);
    State refresh(const water_pami::Phase& main, NativeRangeReader read, void* context);
    const water_scene_lease::Lease* ready_lease(const water_pami::Phase& main) const noexcept;
    const NativeNasWaterScene* ready_scene(const water_pami::Phase& main) const noexcept;
    void owner_changing(std::uintptr_t scene, std::uintptr_t next_cell) noexcept;
    void removed(std::uintptr_t scene) noexcept;
    bool release(const water_pami::Phase& main);

private:
    water_scene_lease::Lease lease_;
    water_pami::Phase main_{}, holding_{};
    NativeNasWaterScene source_{};
    std::uintptr_t image_ = 0;
    std::uintptr_t owner_cell_ = 0, owner_header_ = 0;
    State state_ = State::empty;
};

}  // namespace pywel
