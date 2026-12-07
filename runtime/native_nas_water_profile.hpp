#pragma once

#include "native_nas_water_collision.hpp"
#include "native_nas_water_registration.hpp"
#include "native_nas_water_retirement.hpp"

#include <algorithm>

namespace pywel {

struct NativeNasWaterEntry {
    std::uintptr_t rva;
    std::array<std::uint8_t, 16> bytes;
};

struct NativeNasWaterProfile {
    const NativeNasWaterLayout& queue;
    const NativeNasWaterSceneTypes& types;
    const NativeNasWaterRegistrationSites& registration;
    const NativeNasWaterRetirementSites& retirement;
    const NativeNasWaterRemovalSites& removal;
    std::uintptr_t request_table, transform;
    NativeNasWaterEntry pami_ctor;
    NativeNasWaterEntry path_ctor;
    NativeNasWaterEntry path_dtor;
    NativeNasWaterEntry path_assign;
    NativeNasWaterEntry pami_load;
    NativeNasWaterEntry pami_dtor;
    NativeNasWaterEntry scene_copy;
    NativeNasWaterEntry scene_destroy;
    NativeNasWaterEntry scene_init;
    NativeNasWaterEntry owner_set;
    NativeNasWaterEntry owner_remove;
    NativeNasWaterEntry scene_metadata;
    NativeNasWaterEntry scene_clone;
    NativeNasWaterEntry quiescent_scene;
    NativeNasWaterEntry mesh_begin;
    NativeNasWaterEntry mesh_end;
    NativeNasWaterEntry mesh_bind;
};

inline constexpr NativeNasWaterProfile nas_water_retained_profile{
    nas_water_retained_layout, nas_water_retained_scene_types, nas_water_retained_registration,
    nas_water_retained_retirement, nas_water_retained_removal, 0x5f66450, nas_water_get_transform_rva,
    {0x3a371b0, {0x4c,0x8b,0xdc,0x49,0x89,0x4b,0x08,0x53,0x57,0x48,0x83,0xec,0x28,0x48,0x8b,0xd9}},  // pami_ctor
    {0x14a6020, {0x48,0x8b,0xc4,0x48,0x89,0x58,0x18,0x48,0x89,0x48,0x08,0x55,0x56,0x57,0x41,0x54}},  // path_ctor
    {0x3e5fc0, {0x48,0x89,0x5c,0x24,0x10,0x48,0x89,0x74,0x24,0x18,0x57,0x48,0x83,0xec,0x20,0x48}},  // path_dtor
    {0x158cbd0, {0x48,0x89,0x5c,0x24,0x08,0x48,0x89,0x74,0x24,0x10,0x57,0x48,0x83,0xec,0x30,0x4c}},  // path_assign
    {0x3a37230, {0x48,0x89,0x5c,0x24,0x08,0x48,0x89,0x74,0x24,0x10,0x48,0x89,0x7c,0x24,0x18,0x55}},  // pami_load
    {0x2fe45e0, {0x48,0x89,0x5c,0x24,0x10,0x48,0x89,0x4c,0x24,0x08,0x57,0x48,0x83,0xec,0x20,0x8b}},  // pami_dtor
    {0x32ad2d0, {0x48,0x89,0x4c,0x24,0x08,0x53,0x56,0x57,0x48,0x83,0xec,0x20,0x48,0x8b,0xfa,0x48}},  // scene_copy
    {0x38e8450, {0xe9,0x3b,0xe9,0xd8,0x0c,0x6f,0xe9,0xd6,0xb1,0x37,0xff,0x2f,0x41,0xe9,0xed,0xed}},  // scene_destroy
    {0x38e8760, {0x48,0x89,0x5c,0x24,0x10,0x55,0x56,0x57,0x41,0x54,0x41,0x55,0x41,0x56,0x41,0x57}},  // scene_init
    {0x38ea9e0, {0x48,0x89,0x5c,0x24,0x08,0x48,0x89,0x74,0x24,0x10,0x57,0x48,0x83,0xec,0x20,0x48}},  // owner_set
    {0x3de6500, {0x48,0x89,0x5c,0x24,0x18,0x48,0x89,0x54,0x24,0x10,0x48,0x89,0x4c,0x24,0x08,0x55}},  // owner_remove
    {0x50c780, {0xe9,0x0b,0x00,0x00,0x00,0xcc,0xcc,0xcc,0xcc,0xcc,0xcc,0xcc,0xcc,0xcc,0xcc,0xcc}},  // scene_metadata
    {0x3d5f30, {0x48,0x89,0x5c,0x24,0x08,0x48,0x89,0x6c,0x24,0x10,0x48,0x89,0x74,0x24,0x18,0x57}},  // scene_clone
    {0x2905a40, {0x48,0x89,0x5c,0x24,0x08,0x48,0x89,0x74,0x24,0x10,0x57,0x48,0x83,0xec,0x20,0x48}},  // quiescent_scene
    {0x3e4fd0, {0x80,0x49,0x1a,0x02,0xc3,0xcc,0xcc,0xcc,0xcc,0xcc,0xcc,0xcc,0xcc,0xcc,0xcc,0xcc}},  // mesh_begin
    {0x3e4fe0, {0x80,0x61,0x1a,0xfd,0xc3,0xcc,0xcc,0xcc,0xcc,0xcc,0xcc,0xcc,0xcc,0xcc,0xcc,0xcc}},  // mesh_end
    {0x36f0aa0, {0x48,0x89,0x5c,0x24,0x08,0x48,0x89,0x74,0x24,0x10,0x57,0x48,0x83,0xec,0x30,0x48}},  // mesh_bind
};

constexpr NativeNasWaterEntry nas_water_relocated(NativeNasWaterEntry entry, std::uintptr_t rva) noexcept
{
    entry.rva = rva;
    return entry;
}

inline constexpr NativeNasWaterProfile nas_water_26776744_profile{
    nas_water_26776744_layout, nas_water_26776744_scene_types, nas_water_26776744_registration,
    nas_water_26776744_retirement, nas_water_26776744_removal, 0x5fe3b30, 0x2967f50,
    nas_water_relocated(nas_water_retained_profile.pami_ctor, 0x3ab56d0),
    nas_water_relocated(nas_water_retained_profile.path_ctor, 0x14e6ac0),
    nas_water_relocated(nas_water_retained_profile.path_dtor, 0x3e7360),
    nas_water_relocated(nas_water_retained_profile.path_assign, 0x15ceb10),
    nas_water_relocated(nas_water_retained_profile.pami_load, 0x3ab5750),
    nas_water_relocated(nas_water_retained_profile.pami_dtor, 0x30527d0),
    nas_water_relocated(nas_water_retained_profile.scene_copy, 0x331d390),
    {0x39656c0, {0xe9,0x4b,0x39,0xd1,0x0c,0x55,0xcc,0x68,0xf6,0xc6,0x65,0xe9,0x7b,0xe9,0x72,0}},
    nas_water_relocated(nas_water_retained_profile.scene_init, 0x39659d0),
    nas_water_relocated(nas_water_retained_profile.owner_set, 0x3967c50),
    nas_water_relocated(nas_water_retained_profile.owner_remove, 0x3e68240),
    nas_water_relocated(nas_water_retained_profile.scene_metadata, 0x538040),
    nas_water_relocated(nas_water_retained_profile.scene_clone, 0x3d9f60),
    nas_water_relocated(nas_water_retained_profile.quiescent_scene, 0x2968340),
    nas_water_relocated(nas_water_retained_profile.mesh_begin, 0x3e6370),
    nas_water_relocated(nas_water_retained_profile.mesh_end, 0x3e6380),
    nas_water_relocated(nas_water_retained_profile.mesh_bind, 0x376af60),
};

// Pinned stock 2.06 Scene and river resource lifecycle. The ASI keeps this
// profile offline until its startup and combined resident update are qualified.
inline constexpr NativeNasWaterProfile nas_water_27031466_profile{
    nas_water_27031466_layout, nas_water_27031466_scene_types, nas_water_27031466_registration,
    nas_water_27031466_retirement, nas_water_27031466_removal, 0x6172068, 0x2a8afb0,
    nas_water_relocated(nas_water_retained_profile.pami_ctor, 0x3c14af0),
    nas_water_relocated(nas_water_retained_profile.path_ctor, 0x156f570),
    nas_water_relocated(nas_water_retained_profile.path_dtor, 0x3f20c0),
    nas_water_relocated(nas_water_retained_profile.path_assign, 0x1656d50),
    nas_water_relocated(nas_water_retained_profile.pami_load, 0x3c14b70),
    {0x30ca2e0, {0xe9,0xdb,0xd8,0xda,0xb,0x8e,0x21,0x26,0x31,0xf2,0x16,0x69,0x95,0x9f,0xf,0x82}},
    nas_water_relocated(nas_water_retained_profile.scene_copy, 0x3470af0),
    {0x3ac27e0, {0xe9,0x6b,0x9a,0x30,0xd,0x87,0xe5,0x91,0xf,0x85,0x39,0x14,0x24,0x0,0x2e,0x4f}},
    nas_water_relocated(nas_water_retained_profile.scene_init, 0x3ac2af0),
    nas_water_relocated(nas_water_retained_profile.owner_set, 0x3ac4d60),
    nas_water_relocated(nas_water_retained_profile.owner_remove, 0x3fca0e0),
    nas_water_relocated(nas_water_retained_profile.scene_metadata, 0x5688a0),
    nas_water_relocated(nas_water_retained_profile.scene_clone, 0x3e58a0),
    nas_water_relocated(nas_water_retained_profile.quiescent_scene, 0x2a8b3a0),
    nas_water_relocated(nas_water_retained_profile.mesh_begin, 0x3f0f60),
    nas_water_relocated(nas_water_retained_profile.mesh_end, 0x3f0f70),
    nas_water_relocated(nas_water_retained_profile.mesh_bind, 0x38c2460),
};

inline bool matches_nas_water_entry(
    std::uintptr_t image, const NativeNasWaterEntry& entry, NativeRangeReader read, void* context) noexcept
{
    std::array<std::uint8_t, 16> observed{};
    return read(context, image + entry.rva, observed) == observed.size() && observed == entry.bytes;
}

// Primary type identity comes from construction. A method's position inside
// a table cannot establish the table start from an older build's slot number.
inline bool matches_nas_water_206_mesh_primary(
    std::uintptr_t image, const NativeNasWaterSceneTypes& types, NativeRangeReader read, void* context) noexcept
{
    if (!read || !image) return false;
    constexpr std::uintptr_t publication = 0x38b3398;
    constexpr std::array<std::uint8_t, 3> lea{0x48,0x8d,0x05}, store{0x48,0x89,0x03};
    std::array<std::uint8_t, 10> code{};
    if (read(context, image + publication, code) != code.size()
        || !std::equal(lea.begin(), lea.end(), code.begin())
        || !std::equal(store.begin(), store.end(), code.begin() + 7)
        || static_cast<std::int64_t>(publication + 7) + native_bytes::value_at<std::int32_t>(code, 3)
            != static_cast<std::int64_t>(types.mesh)) return false;
    const auto slot = [&](std::uintptr_t offset, std::uintptr_t expected) {
        std::array<std::uint8_t, sizeof(std::uintptr_t)> bytes{};
        return read(context, image + types.mesh + offset, bytes) == bytes.size()
            && native_bytes::value_at<std::uintptr_t>(bytes, 0) == image + expected;
    };
    return slot(0x298, 0x38bbdb0) && slot(0x4e0, 0x38b56c0);
}

inline bool matches_nas_water_scene_image(
    std::uintptr_t image, const NativeNasWaterProfile& profile, NativeRangeReader read, void* context) noexcept
{
    if (!read || !image) {
        return false;
    }
    for (const auto& entry : {profile.pami_ctor, profile.path_ctor, profile.path_dtor, profile.path_assign,
                              profile.pami_load, profile.pami_dtor, profile.scene_copy, profile.scene_destroy,
                              profile.scene_init, profile.owner_set, profile.owner_remove, profile.scene_metadata,
                              profile.scene_clone, profile.quiescent_scene, profile.mesh_begin,
                              profile.mesh_end, profile.mesh_bind}) {
        if (!matches_nas_water_entry(image, entry, read, context)) {
            return false;
        }
    }
    if (profile.transform == nas_water_26776744_profile.transform
        || profile.transform == nas_water_27031466_profile.transform) {
        // The unparented accessor copies the complete tiled placement from the Scene.
        constexpr std::array<std::uint8_t, 22> loads{
            0x8b,0x81,0xf8,0x01,0,0,
            0xc5,0xfc,0x10,0x81,0xd0,0x01,0,0,
            0xc5,0xfb,0x10,0x89,0xf0,0x01,0,0,
        };
        constexpr std::array<std::uint8_t, 22> current_loads{
            0x8b,0x81,0xe8,0x01,0,0,
            0xc5,0xfc,0x10,0x81,0xc0,0x01,0,0,
            0xc5,0xfb,0x10,0x89,0xe0,0x01,0,0,
        };
        const auto& expected = profile.transform == nas_water_27031466_profile.transform ? current_loads : loads;
        std::array<std::uint8_t, loads.size()> observed{};
        if (profile.types.layout.transform != native_bytes::value_at<std::uint32_t>(expected, 10)
            || read(context, image + profile.transform + 0x95, observed) != observed.size() || observed != expected) {
            return false;
        }
    }
    const auto slot = [&](std::uintptr_t table, std::uintptr_t offset, std::uintptr_t entry) {
        std::array<std::uint8_t, sizeof(std::uintptr_t)> bytes{};
        return read(context, image + table + offset, bytes) == bytes.size()
            && native_bytes::value_at<std::uintptr_t>(bytes, 0) == image + entry;
    };
    if (profile.transform == nas_water_27031466_profile.transform) {
        if (!matches_nas_water_206_mesh_primary(image, profile.types, read, context)) return false;
        // The retained Bind API takes a direct typed PAMI reference. The adjacent
        // reflected-value setter dereferences RDX first and has the same prologue;
        // a prologue match alone cannot qualify this ABI.
        constexpr std::array<std::uint8_t, 24> typed_bind{0x48,0x8d,0xb1,0x38,0x1,0x0,0x0,0x48,0x3b,0xd6,0xf,0x84,0xef,0x0,0x0,0x0,0x48,0x8b,0xce,0xe8,0x46,0x2f,0x35,0x0};
        constexpr std::array<std::uint8_t, 18> rebind{
            0x48,0x8b,0x06,0x45,0x33,0xc0,0x48,0x8b,0xd7,0x48,0x8b,0xce,
            0xff,0x90,0x98,0x01,0,0,
        };
        std::array<std::uint8_t, typed_bind.size()> observed_bind{};
        std::array<std::uint8_t, rebind.size()> observed_rebind{};
        if (profile.mesh_bind.rva != 0x38c2460
            || read(context, image + 0x38c2472, observed_bind) != observed_bind.size()
            || observed_bind != typed_bind
            || read(context, image + 0x38c248a, observed_rebind) != observed_rebind.size()
            || observed_rebind != rebind) return false;
        const auto field = [&]<std::size_t N>(std::uintptr_t rva, const std::array<std::uint8_t, N>& instruction,
                                               std::size_t displacement, std::size_t expected) {
            std::array<std::uint8_t, N> observed{};
            return read(context, image + rva, observed) == observed.size()
                && observed == instruction && native_bytes::value_at<std::uint32_t>(observed, displacement) == expected;
        };
        const auto& layout = profile.types.layout;
        std::array<std::uint8_t, 4> owner_cell{}, owner_interface{}, retiring{};
        constexpr std::array<std::uint8_t, 4> cell_bytes{0x48,0x8d,0x59,0x78};
        constexpr std::array<std::uint8_t, 4> interface_bytes{0x4c,0x8d,0x72,0x28};
        constexpr std::array<std::uint8_t, 4> retiring_bytes{0x45,0x38,0x7e,0x15};
        if (!field(0x3ac2b72, std::array<std::uint8_t, 6>{0x8b,0x87,0x08,0x02,0,0}, 2, layout.component_count)
            || !field(0x3ac2b81, std::array<std::uint8_t, 7>{0x48,0x8b,0x87,0x00,0x02,0,0}, 3, layout.components)
            || !field(0x3ac2cb1, std::array<std::uint8_t, 6>{0x8b,0x9f,0x28,0x02,0,0}, 2, layout.child_count)
            || !field(0x3ac2d70, std::array<std::uint8_t, 7>{0x48,0x8b,0x87,0x20,0x02,0,0}, 3, layout.children)
            || !field(0x401192a, std::array<std::uint8_t, 8>{0xc5,0xf8,0x10,0x82,0xf0,0x01,0,0}, 4, layout.uuid)
            || read(context, image + profile.owner_set.rva + 0xf, owner_cell) != owner_cell.size()
            || owner_cell != cell_bytes
            || read(context, image + profile.owner_remove.rva + 0x27, owner_interface) != owner_interface.size()
            || owner_interface != interface_bytes
            || read(context, image + profile.owner_remove.rva + 0x45, retiring) != retiring.size()
            || retiring != retiring_bytes
            || !slot(profile.types.reference, 0x1b8, profile.mesh_begin.rva)
            || !slot(profile.types.reference, 0x1c0, profile.mesh_end.rva)) {
            return false;
        }
    }
    return slot(profile.types.scene, 0x2a8, profile.scene_init.rva)
        && slot(profile.types.scene, 0x400, profile.owner_set.rva)
        && slot(profile.types.scene, 8, profile.scene_metadata.rva)
        && slot(profile.types.descriptor, 0x10, profile.scene_clone.rva)
        && slot(profile.types.reference, 0x2c0, profile.pami_load.rva)
        && slot(profile.types.reference, 0, profile.pami_dtor.rva)
        && matches_nas_water_get_transform(image, read, context, profile.transform);
}

}  // namespace pywel
