#pragma once

#include "native_bytes.hpp"
#include "native_water_scene_graph.hpp"
#include "native_water_scene_layout.hpp"
#include "nas_water_assets.hpp"

#include <optional>
#include <string_view>

namespace pywel {

struct NativeNasWaterSceneTypes {
    std::uintptr_t scene, mesh, reference, collection, parent, child, container, descriptor, cold, summer;
    NativeWaterSceneLayout layout;
    bool completed_firm_cold = false;
};

inline constexpr NativeNasWaterSceneTypes nas_water_retained_scene_types{
    0x590d1b8, 0x601c330, 0x6015150, 0x60eaba0, 0x6096520, 0x610edb8,
    0x5f93900, 0x590bcf8, 0x6094e38, 0x6093528, {},
};

inline constexpr NativeNasWaterSceneTypes nas_water_26776744_scene_types{
    0x598e650, 0x609e650, 0x6097df0, 0x616c730, 0x61193b0, 0x61907c0,
    0x6012b20, 0x598d178, 0x61161f0, 0x6116ef8, {0x1d0},
};

inline constexpr NativeNasWaterSceneTypes nas_water_27031466_scene_types{
    0x5b1c038, 0x622ab20, 0x6223938, 0x62f94f0, 0x62a5000, 0x631cc88,
    0x619ebf8, 0x5b1ab90, 0x62a3840, 0x62a2370, water_scene_27031466_layout, true,
};

// The native accessor resolves parent transforms after deferred main-owner admission.
using NativeNasWaterTransform = bool (*)(void* context, std::uintptr_t scene,
    water_scene_graph::TiledTransform& output) noexcept;

struct NativeNasWaterScene {
    std::uintptr_t scene;
    std::uintptr_t mesh;
    water_scene_graph::TiledTransform transform;
};

struct NativeNasCurtainScene {
    std::uintptr_t scene;
    std::uintptr_t effect;
    water_scene_graph::TiledTransform transform;
};

struct NativeNasCurtainSceneSites {
    const NativeNasWaterSceneTypes& scene;
    std::uintptr_t effect, reference, resource, instance;
};

inline constexpr NativeNasCurtainSceneSites nas_curtain_26776744_scene{
    nas_water_26776744_scene_types, 0x5fe0498, 0x5fe1638, 0x5fd7e98, 0x6000f50,
};
inline constexpr NativeNasCurtainSceneSites nas_curtain_27031466_scene{
    nas_water_27031466_scene_types, 0x616c4c0, 0x616c958, 0x615c7e8, 0x618cf80,
};
bool matches_nas_curtain_effect_206(
    std::uintptr_t image, NativeRangeReader read, void* context, const NativeNasCurtainSceneSites& sites) noexcept;

enum class NasCurtainSceneObservation { unrelated, placement, original_effect };

// Only for a naturally owned initializer callback with the selected stock types.
// Nothing borrowed from the Scene survives the callback.
NasCurtainSceneObservation inspect_initialized_nas_curtain(
    std::uintptr_t image, std::uintptr_t scene, NativeRangeReader read, void* context,
    const NativeNasCurtainSceneSites& sites = nas_curtain_26776744_scene) noexcept;

// The construction route permits the exact reflected owner until Add
// publishes the weak backlink. After Add only the live backlink is valid.
std::uintptr_t inspect_nas_private_curtain(
    std::uintptr_t image, std::uintptr_t scene, std::string_view effect, bool before_add,
    NativeRangeReader read, void* context,
    const NativeNasCurtainSceneSites& sites = nas_curtain_26776744_scene) noexcept;

// Qualifies the two authored Nas lip-ripple placements under UID 43. The
// retained PAE carries the bottom-waterfall audio emitter as well as the decal.
struct NativeNasCurtainRipple {
    std::uintptr_t scene = 0, effect = 0;
    bool operator==(const NativeNasCurtainRipple&) const = default;
};
using NativeNasCurtainRipples = std::array<NativeNasCurtainRipple, 2>;

// An absent child leaves its slot empty when the other child qualifies.
// Ambiguous or unstable ownership refuses the snapshot.
std::optional<NativeNasCurtainRipples> read_nas_curtain_ripples(
    std::uintptr_t image, const NativeNasCurtainScene& source, std::uintptr_t collection,
    NativeRangeReader read, void* context,
    const NativeNasCurtainSceneSites& sites = nas_curtain_26776744_scene) noexcept;

// Observe the exact placed spray meshes. Their presence says nothing about
// active emitters or the waterfall's contact behavior.
bool observe_nas_curtain_spray_meshes(
    std::uintptr_t image, const NativeNasCurtainScene& source, std::uintptr_t collection,
    NativeRangeReader read, void* context,
    const NativeNasCurtainSceneSites& sites = nas_curtain_26776744_scene) noexcept;

// Takes a structural snapshot of the main contact meshes at west Nas UID 411.
// The observation does not describe whether a contact is enabled or fired.
bool observe_nas_west_curtain_contact_meshes(
    std::uintptr_t image, const NativeNasCurtainScene& source, std::uintptr_t collection,
    NativeRangeReader read, void* context, const NativeNasCurtainSceneSites& sites) noexcept;

struct NativeNasCurtainInstance {
    std::uintptr_t instance, resource;
    std::uint64_t identity;
    std::uint32_t flags;
    bool enabled;
    bool usable;
    bool operator==(const NativeNasCurtainInstance&) const = default;
};

// Caller holds the Scene and its collection. This is a structural snapshot,
// with no claim about renderer completion or optical disappearance.
std::optional<NativeNasCurtainInstance> read_nas_curtain_instance(
    std::uintptr_t image, std::uintptr_t scene, std::uintptr_t effect, std::uintptr_t collection,
    std::string_view private_reference, NativeRangeReader read, void* context,
    const NativeNasCurtainSceneSites& sites = nas_curtain_26776744_scene) noexcept;

std::optional<NativeNasCurtainInstance> read_nas_curtain_ripple_instance(
    std::uintptr_t image, const NativeNasCurtainScene& source, std::uintptr_t collection,
    const NativeNasCurtainRipples& ripples, std::size_t index, NativeRangeReader read, void* context,
    const NativeNasCurtainSceneSites& sites = nas_curtain_26776744_scene) noexcept;

std::optional<NativeNasWaterScene> inspect_nas_water_scene(
    std::uintptr_t image, std::uintptr_t scene, NativeRangeReader read, void* context,
    const NativeNasWaterSceneTypes& types = nas_water_retained_scene_types,
    NativeNasWaterTransform transform = nullptr) noexcept;

// Initializer-only structural admission. Exact placement UUID, initialized
// original mesh and valid local packet are required. It grants no world position.
std::optional<NativeNasWaterScene> inspect_nas_water_candidate(
    std::uintptr_t image, std::uintptr_t scene, NativeRangeReader read, void* context,
    const NativeNasWaterSceneTypes& types) noexcept;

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
                 const NativeNasWaterSceneTypes& types = nas_water_retained_scene_types,
                 NativeNasWaterTransform transform = nullptr);
    bool capture_curtain(const water_pami::Phase& main, std::uint32_t initializer_thread,
                         std::uintptr_t image, std::uintptr_t scene, const water_scene_lease::Native& native,
                         NativeRangeReader read, void* context,
                         const NativeNasCurtainSceneSites& sites = nas_curtain_26776744_scene);
    State refresh(const water_pami::Phase& main, NativeRangeReader read, void* context);
    const water_scene_lease::Lease* ready_lease(const water_pami::Phase& main) const noexcept;
    const NativeNasWaterScene* ready_scene(const water_pami::Phase& main) const noexcept;
    const NativeNasCurtainScene* ready_curtain(const water_pami::Phase& main) const noexcept;
    void owner_changing(std::uintptr_t scene, std::uintptr_t next_cell) noexcept;
    void removed(std::uintptr_t scene) noexcept;
    bool release(const water_pami::Phase& main);

private:
    bool acquire(const water_pami::Phase& main, std::uint32_t initializer_thread, std::uintptr_t image,
                 std::uintptr_t scene, const water_scene_lease::Native& native, NativeRangeReader read, void* context,
                 const NativeNasWaterSceneTypes& types);
    water_scene_lease::Lease lease_;
    water_pami::Phase main_{}, holding_{};
    NativeNasWaterScene source_{};
    NativeNasCurtainScene curtain_{};
    const NativeNasCurtainSceneSites* curtain_sites_ = nullptr;
    NativeNasWaterSceneTypes types_{};
    NativeNasWaterTransform transform_ = nullptr;
    water_scene_graph::TiledTransform local_transform_{};
    bool world_resolved_ = false;
    std::uintptr_t image_ = 0;
    std::uintptr_t owner_cell_ = 0, owner_header_ = 0;
    State state_ = State::empty;
};

}  // namespace pywel
