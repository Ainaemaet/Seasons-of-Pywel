#include "nas_water_assets.hpp"

#include <algorithm>
#include <string>
#include <string_view>

namespace pywel {
namespace {

using namespace std::literals;

// The exact project-authored Solid recipe from ice.cpp in the retained
// Build 199 source. Its material also appears in the Build 194 source.
constexpr std::string_view solid_water_material =
    "\n\t\t\t<Common MaterialName=\"MultiTextured\" TileType=\"Ground\">"
    "\n\t\t\t\t<RepresentColor x=\"0.8\" y=\"0.82\" z=\"0.85\"/>"
    "\n\t\t\t</Common>"
    "\n\t\t\t<Permutations DisableTessellation=\"1\"/>"
    "\n\t\t\t<Parameters>"
    "\n\t\t\t\t<MaterialParameterTexture Name=\"_baseColorTexture\" Value=\"object/texture/ice_noncrack_01.dds\"/>"
    "\n\t\t\t\t<MaterialParameterTexture Name=\"_normalTexture\" Value=\"object/texture/ice_noncrack_01_n.dds\"/>"
    "\n\t\t\t\t<MaterialParameterTexture Name=\"_materialTexture\" Value=\"object/texture/ice_noncrack_01_sp.dds\"/>"
    "\n\t\t\t\t<MaterialParameterTexture Name=\"_heightTexture\" Value=\"texture/nonetexture0x000000.dds\"/>"
    "\n\t\t\t\t<MaterialParameterColor Name=\"_tintColor\" Value=\"0.900000 0.920000 0.950000\"/>"
    "\n\t\t\t\t<MaterialParameterFloat Name=\"_terrainBlend\" Value=\"0.000000\"/>"
    "\n\t\t\t\t<MaterialParameterUint Name=\"_materialInfo\" Value=\"5\"/>"
    "\n\t\t\t</Parameters>"
    "\n\t\t";

constexpr auto water_material = "<Material PrimitiveName=\"shader\">"sv;
constexpr auto end_material = "</Material>"sv;
constexpr auto fluid_trigger = "\x13\0\0\0FluidPhysicsTrigger"sv;
constexpr auto frozen_trigger = "\x13\0\0\0FrozenPhysicsTrigge"sv;
constexpr auto water_physics = "\x05\0\0\0water"sv;
constexpr auto solid_physics = "\x05\0\0\0stone"sv;
static_assert(fluid_trigger.size() == frozen_trigger.size());
static_assert(water_physics.size() == solid_physics.size());

// DefaultSolidGroup in the retained typed meshinfo reader resolves offset
// 3739 to the present StaticMesh collision group on this exact input.
constexpr std::size_t group_offset = 3739;

std::uint64_t fingerprint(std::span<const std::uint8_t> bytes)
{
    std::uint64_t hash = 0xcbf29ce484222325;
    for (const auto byte : bytes) {
        hash = (hash ^ byte) * 0x100000001b3;
    }
    return hash;
}

std::string_view view(std::span<const std::uint8_t> bytes)
{
    return {reinterpret_cast<const char*>(bytes.data()), bytes.size()};
}

}  // namespace

std::optional<NasSolidWaterAssets> prepare_nas_solid_water_assets(
    std::span<const std::uint8_t> pami, std::span<const std::uint8_t> meshinfo)
{
    if (pami.size() != 951 || fingerprint(pami) != 0x05f587f0d403e113
        || meshinfo.size() != 3983 || fingerprint(meshinfo) != 0xc31139d8186d025f) {
        return std::nullopt;
    }

    const auto surface = view(pami);
    const auto start = surface.find(water_material);
    const auto end = surface.find(end_material, start);
    const auto physics = view(meshinfo);
    const auto material = physics.find(water_physics);
    const auto trigger = physics.find(fluid_trigger);
    if (start == std::string_view::npos || end == std::string_view::npos
        || material == std::string_view::npos || trigger == std::string_view::npos
        || physics.substr(group_offset, 4) != "\x08\0\0\0"sv) {
        return std::nullopt;
    }

    const auto body = start + water_material.size();
    std::string solid_surface(surface);
    solid_surface.replace(body, end - body, solid_water_material);
    NasSolidWaterAssets result{
        {solid_surface.begin(), solid_surface.end()},
        {meshinfo.begin(), meshinfo.end()},
    };
    std::copy(solid_physics.begin(), solid_physics.end(), result.meshinfo.begin() + material);
    std::copy(frozen_trigger.begin(), frozen_trigger.end(), result.meshinfo.begin() + trigger);
    result.meshinfo[group_offset] = 0;
    return result;
}

}  // namespace pywel
