#pragma once

#include <array>
#include <string_view>

namespace pywel {

// Stock build 26776744, group 0017. The shared prefix covers the retained Ice
// shaders and other permutations, which are diagnostic only.
inline constexpr std::string_view nas_ice_shader_prefix = "shadercache__/d3d12/windows/0763a267_ae02ac2c_";

struct NasIceShaderPath {
    std::string_view suffix;
    bool retained;
};

inline constexpr std::array<NasIceShaderPath, 64> nas_ice_shader_paths{{
    {"0_80f879fc_2_37dbce17_0d2ba924.padxil", false},
    {"0_80f879fc_2_37dbce17_2def901b.padxil", false},
    {"0_80f879fc_2_37dbce17_44eb60af.padxil", false},
    {"0_80f879fc_2_37dbce17_48f11a39.padxil", false},
    {"0_80f879fc_2_37dbce17_57d044e0.padxil", false},
    {"0_80f879fc_2_37dbce17_58751a99.padxil", false},
    {"0_80f879fc_2_37dbce17_76b0da89.padxil", false},
    {"0_80f879fc_2_37dbce17_97c09fb8.padxil", false},
    {"0_80f879fc_2_37dbce17_aafbbbdd.padxil", false},
    {"0_80f879fc_2_5b438e1b_0d2ba924.padxil", false},
    {"0_80f879fc_2_5b438e1b_2def901b.padxil", false},
    {"0_80f879fc_2_5b438e1b_44eb60af.padxil", false},
    {"0_80f879fc_2_5b438e1b_48f11a39.padxil", false},
    {"0_80f879fc_2_5b438e1b_57d044e0.padxil", false},
    {"0_80f879fc_2_5b438e1b_58751a99.padxil", false},
    {"0_80f879fc_2_5b438e1b_76b0da89.padxil", false},
    {"0_80f879fc_2_5b438e1b_97c09fb8.padxil", false},
    {"0_80f879fc_2_5b438e1b_aafbbbdd.padxil", false},
    {"0_80f879fc_2_942e89f2_2def901b.padxil", false},
    {"0_80f879fc_2_942e89f2_44eb60af.padxil", false},
    {"0_80f879fc_2_942e89f2_57d044e0.padxil", false},
    {"0_80f879fc_2_942e89f2_58751a99.padxil", false},
    {"0_80f879fc_2_942e89f2_97c09fb8.padxil", false},
    {"0_80f879fc_2_942e89f2_aafbbbdd.padxil", false},
    {"0_80f879fc_2_deba1dcd_0f3ccc19.padxil", false},
    {"0_80f879fc_2_deba1dcd_33364d46.padxil", true},
    {"0_80f879fc_2_deba1dcd_4f0d0c84.padxil", false},
    {"0_80f879fc_2_deba1dcd_6d51557a.padxil", false},
    {"0_80f879fc_2_deba1dcd_80ea4061.padxil", true},
    {"0_80f879fc_2_deba1dcd_8d1f5a87.padxil", false},
    {"0_80f879fc_2_deba1dcd_94d73fd4.padxil", false},
    {"0_80f879fc_2_deba1dcd_af30df44.padxil", false},
    {"0_80f879fc_2_deba1dcd_c946befe.padxil", false},
    {"0_80f879fc_2_deba1dcd_ca6743d7.padxil", false},
    {"0_80f879fc_2_deba1dcd_e7f74163.padxil", false},
    {"0_80f879fc_2_deba1dcd_f27559d7.padxil", false},
    {"0_80f879fc_2_fb6b6c7d_2def901b.padxil", false},
    {"0_80f879fc_2_fb6b6c7d_44eb60af.padxil", false},
    {"0_80f879fc_2_fb6b6c7d_57d044e0.padxil", false},
    {"0_80f879fc_2_fb6b6c7d_58751a99.padxil", false},
    {"0_80f879fc_2_fb6b6c7d_97c09fb8.padxil", false},
    {"0_80f879fc_2_fb6b6c7d_aafbbbdd.padxil", false},
    {"0_80f879fc_2_fe11a308_0f3ccc19.padxil", false},
    {"0_80f879fc_2_fe11a308_4f0d0c84.padxil", false},
    {"0_80f879fc_2_fe11a308_8d1f5a87.padxil", false},
    {"0_80f879fc_2_fe11a308_c946befe.padxil", false},
    {"0_80f879fc_2_fe11a308_ca6743d7.padxil", false},
    {"0_80f879fc_2_fe11a308_e7f74163.padxil", false},
    {"4_b622bd95_2_37e63e89_4f0d0c84.padxil", false},
    {"4_b622bd95_2_37e63e89_8d1f5a87.padxil", false},
    {"4_b622bd95_2_8ea7318c_33364d46.padxil", true},
    {"4_b622bd95_2_8ea7318c_4f0d0c84.padxil", false},
    {"4_b622bd95_2_8ea7318c_80ea4061.padxil", true},
    {"4_b622bd95_2_8ea7318c_8d1f5a87.padxil", false},
    {"4_b622bd95_2_8ea7318c_94d73fd4.padxil", false},
    {"4_b622bd95_2_8ea7318c_f27559d7.padxil", false},
    {"4_b622bd95_2_deba1dcd_33364d46.padxil", true},
    {"4_b622bd95_2_deba1dcd_4f0d0c84.padxil", false},
    {"4_b622bd95_2_deba1dcd_80ea4061.padxil", true},
    {"4_b622bd95_2_deba1dcd_8d1f5a87.padxil", false},
    {"4_b622bd95_2_deba1dcd_94d73fd4.padxil", false},
    {"4_b622bd95_2_deba1dcd_f27559d7.padxil", false},
    {"4_b622bd95_2_fe11a308_4f0d0c84.padxil", false},
    {"4_b622bd95_2_fe11a308_8d1f5a87.padxil", false},
}};
static_assert(nas_ice_shader_paths.size() <= 64);

}  // namespace pywel
