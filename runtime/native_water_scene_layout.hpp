#pragma once

#include <cstddef>

namespace pywel {

struct NativeWaterSceneLayout {
    std::size_t transform = 0x1cc;
    std::size_t uuid = 0x200;
    std::size_t components = 0x210;
    std::size_t component_count = 0x218;
    std::size_t children = 0x230;
    std::size_t child_count = 0x238;
};

inline constexpr NativeWaterSceneLayout water_scene_27031466_layout{
    0x1c0, 0x1f0, 0x200, 0x208, 0x220, 0x228,
};

}  // namespace pywel
