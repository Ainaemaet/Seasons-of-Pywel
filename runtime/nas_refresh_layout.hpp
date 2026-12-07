#pragma once
#include <cstdint>

namespace pywel::terrain_refresh
{
// D3D12 enhanced barriers are present in the game runtime. The build SDK
// predates list7. These are the public x64 ABI fields used by Barrier.
struct Subresources
{
    std::uint32_t first, mip_count, first_slice, slice_count, first_plane, plane_count;
};
struct TextureBarrier
{
    std::uint32_t sync_before, sync_after, access_before, access_after, before, after;
    void *resource;
    Subresources range;
    std::uint32_t flags;
};
struct Group
{
    std::uint32_t type, count;
    const void *entries;
};
inline constexpr std::uint32_t unknown = ~0u;
inline constexpr std::uint32_t texture_group = 1, sync_copy = 0x200, access_copy_dest = 0x400, copy_dest = 8;
static_assert(sizeof(Group) == 16 && sizeof(TextureBarrier) == 64);

inline bool covers_mip_zero(const Subresources &r) noexcept
{
    if (!r.mip_count)
        return r.first == 0 || r.first == unknown;
    return r.first == 0 && r.first_slice == 0 && r.slice_count && r.first_plane == 0 && r.plane_count;
}
inline bool restorable(std::uint32_t layout) noexcept
{
    return layout == 0 || layout == 1 || layout == 6 || layout == 7 || layout == 8 || layout == 18 || layout == 19 ||
           layout == 21 || layout == 22 || layout == 23 || layout == 31;
}
inline void observe_layout(std::uint32_t &layout, const TextureBarrier &step) noexcept
{
    if (!covers_mip_zero(step.range))
        return;
    layout = (step.sync_after == 0x80000000u || !restorable(step.after)) ? unknown : step.after;
}
} // namespace pywel::terrain_refresh
