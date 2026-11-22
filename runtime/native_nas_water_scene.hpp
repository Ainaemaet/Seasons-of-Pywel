#pragma once

#include "native_bytes.hpp"
#include "native_water_scene_graph.hpp"

#include <optional>
#include <string_view>

namespace pywel {

inline constexpr char nas_water_original_path[] = "leveldata/hda/hda_55a3878b7a6f005440.pami";

struct NativeNasWaterSceneTypes {
    std::uintptr_t scene, mesh, reference, collection, parent, child, container, descriptor, cold, summer;
    std::size_t transform_offset;
};

inline constexpr NativeNasWaterSceneTypes nas_water_retained_scene_types{
    0x590d1b8, 0x601c330, 0x6015150, 0x60eaba0, 0x6096520, 0x610edb8,
    0x5f93900, 0x590bcf8, 0x6094e38, 0x6093528, 0x1cc,
};

inline constexpr NativeNasWaterSceneTypes nas_water_26776744_scene_types{
    0x598e650, 0x609e650, 0x6097df0, 0x616c730, 0x61193b0, 0x61907c0,
    0x6012b20, 0x598d178, 0x61161f0, 0x6116ef8, 0x1d0,
};

struct NativeNasWaterScene {
    std::uintptr_t scene;
    std::uintptr_t mesh;
    water_scene_graph::TiledTransform transform;
};

std::optional<NativeNasWaterScene> inspect_nas_water_scene(
    std::uintptr_t image, std::uintptr_t scene, NativeRangeReader read, void* context,
    const NativeNasWaterSceneTypes& types = nas_water_retained_scene_types) noexcept;

bool matches_nas_water_mesh_reference(
    std::uintptr_t image, std::uintptr_t mesh, std::string_view path,
    NativeRangeReader read, void* context,
    const NativeNasWaterSceneTypes& types = nas_water_retained_scene_types) noexcept;

// Calls are serialized by the host. Capture runs inside the native initializer
// while its caller still owns the Scene. Ready and release require the host's
// current main-queue/drain authority for the same manager and generation.
class NativeNasWaterSceneCapture {
public:
    enum class State { empty, waiting_for_owner, ready, invalidated };

    bool capture(const water_pami::Phase& main, std::uint32_t initializer_thread,
                 std::uintptr_t image, std::uintptr_t scene, const water_scene_lease::Native& native,
                 NativeRangeReader read, void* context,
                 const NativeNasWaterSceneTypes& types = nas_water_retained_scene_types);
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
    NativeNasWaterSceneTypes types_{};
    std::uintptr_t image_ = 0;
    std::uintptr_t owner_cell_ = 0, owner_header_ = 0;
    State state_ = State::empty;
};

}  // namespace pywel
