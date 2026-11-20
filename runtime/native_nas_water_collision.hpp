#pragma once

#include "native_nas_water_scene.hpp"

#include <array>

namespace pywel {

inline constexpr std::uintptr_t nas_water_get_transform_rva = 0x2905650;
inline constexpr std::uintptr_t nas_water_cold_vtable_rva = 0x6094e38;
inline constexpr std::uintptr_t nas_water_summer_vtable_rva = 0x6093528;

struct NativeNasWaterResourcePair {
    std::uintptr_t parent = 0, child = 0;
    bool operator==(const NativeNasWaterResourcePair&) const = default;
};

std::optional<NativeNasWaterResourcePair> read_nas_water_resource_pair(
    std::uintptr_t image, std::uintptr_t mesh, NativeRangeReader read, void* context,
    const NativeNasWaterSceneTypes& types = nas_water_retained_scene_types) noexcept;

struct NativeNasWaterBaselineEvidence {
    NativeNasWaterResourcePair resources;
    bool cold_physical = false;
    bool summer_physical = false;
    bool operator==(const NativeNasWaterBaselineEvidence&) const = default;
};

std::optional<NativeNasWaterBaselineEvidence> read_nas_water_baseline(
    std::uintptr_t image, std::uintptr_t mesh, NativeRangeReader read, void* context,
    const NativeNasWaterSceneTypes& types = nas_water_retained_scene_types) noexcept;

struct NativeNasWaterCollisionTarget {
    std::uintptr_t image, scene, mesh, collection;
    std::string_view parent_path;
    NativeNasWaterResourcePair resources;
    const NativeNasWaterSceneTypes& types = nas_water_retained_scene_types;
};

enum class NativeNasWaterCollisionGate {
    registration, family, scene, collection, mesh, resource, container, attachment,
    attachment_owner, membership, lifecycle, token, physical_role, transform, changed, ready,
};

struct NativeNasWaterAttachmentEvidence {
    std::uintptr_t address = 0, type = 0;
    std::uint64_t first_token = UINT64_MAX;
    std::uint32_t token_count = 0;
    bool operator==(const NativeNasWaterAttachmentEvidence&) const = default;
};

struct NativeNasWaterCollisionEvidence {
    NativeNasWaterCollisionGate gate = NativeNasWaterCollisionGate::registration;
    std::uintptr_t container = 0;
    std::array<NativeNasWaterAttachmentEvidence, 2> attachments{};
    double height_delta = 0;
};

// The caller holds the initialized candidate and its current typed collection
// in the same native World. The resource pair is from the exact ready Solid donor.
NativeNasWaterCollisionEvidence inspect_nas_water_solid_collision(
    const NativeNasWaterCollisionTarget& target, NativeRangeReader read, void* context) noexcept;

// Thin retains the original river's physical roles and uses a distinct surface donor.
NativeNasWaterCollisionEvidence inspect_nas_water_thin_collision(
    const NativeNasWaterCollisionTarget& target, const NativeNasWaterBaselineEvidence& baseline,
    NativeRangeReader read, void* context) noexcept;

NativeNasWaterCollisionEvidence inspect_nas_water_liquid_collision(
    const NativeNasWaterCollisionTarget& target, const NativeNasWaterBaselineEvidence& baseline,
    NativeRangeReader read, void* context) noexcept;

bool matches_nas_water_get_transform(
    std::uintptr_t image, NativeRangeReader read, void* context,
    std::uintptr_t entry = nas_water_get_transform_rva) noexcept;

std::optional<double> measure_nas_water_height(
    const water_scene_graph::TiledTransform& authored, const water_scene_graph::TiledTransform& observed) noexcept;

}  // namespace pywel
