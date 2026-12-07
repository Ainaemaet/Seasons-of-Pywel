#pragma once

#include <array>
#include <cstdint>

namespace pywel {

struct NasCurtainAsset {
    std::uint16_t id;
    const char* path;
    std::uint32_t bytes;
    const char* sha256;
};

// One prefab and its release effect for each state, in flowing then frozen order.
inline constexpr std::array<NasCurtainAsset, 4> nas_curtain_assets{{
    {340, "pywel/bin__/waterfalls/nas/flowing_df8b571713cb4004.prefab", 5824,
     "f1921d551379f4a636ea663ca36c3352db7977d8217bae279bff9dcd00d294a1"},
    {341, "effect/binary__/releasebin/pywel/waterfalls/nas/flowing_df8b571713cb4004.pae", 60910,
     "df8b571713cb40044bca6b8c2b213a6d5c46847709788a8eff66f1f41f5d0583"},
    {342, "pywel/bin__/waterfalls/nas/frozen_e0b61a0b6af64293.prefab", 5823,
     "aeb81745293a1b6e27e12011a019a8d086578a789ad137efcf680d9fe5bda319"},
    {323, "effect/binary__/releasebin/pywel/waterfalls/nas/frozen_e0b61a0b6af64293.pae", 25186,
     "e0b61a0b6af64293b9fb22cd5dd91909367f53e78bfdb9ca68cab5383ed1f6f2"},
}};

}  // namespace pywel
