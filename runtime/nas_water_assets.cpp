#include "nas_water_assets.hpp"

#include "native_bytes.hpp"

#include <algorithm>
#include <cstdio>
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

// Build 199 SurfaceIce with its native default frost and stock texture bindings.
std::string translucent_ice_material(bool thick)
{
    constexpr std::string_view parameters =
        "\n\t\t\t<Common MaterialName=\"Ice\"><RepresentColor x=\"0\" y=\"0\" z=\"0\"/></Common>"
        "\n\t\t\t<Permutations/>"
        "\n\t\t\t<Parameters>"
        "\n\t\t\t\t<MaterialParameterTexture Name=\"_normalTexture\" Value=\"object/texture/ice_noncrack_01_n.dds\"/>"
        "\n\t\t\t\t<MaterialParameterTexture Name=\"_heightTexture\" Value=\"texture/nonetexture0x000000.dds\"/>"
        "\n\t\t\t\t<MaterialParameterTexture Name=\"_surfaceIceCrackNormalMap\" Value=\"object/texture/ice_noncrack_01_n.dds\"/>"
        "\n\t\t\t\t<MaterialParameterColor Name=\"_snowColor\" Value=\"0.900000 0.920000 0.950000\"/>"
        "\n\t\t\t\t<MaterialParameterFloat Name=\"_snowAmount\" Value=\"";
    const auto frost = thick ? "0.450000" : "0.080000";
    const auto crack_color = thick ? "0.400000 0.550000 0.650000" : "0.211765 0.329412 0.372549";
    return std::string(parameters) + frost
        + "\"/>\n\t\t\t\t\t<MaterialParameterColor Name=\"_iceCrackColor\" Value=\""
        + crack_color + "\"/>\n\t\t\t\t</Parameters>\n\t\t";
}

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

std::uint64_t fingerprint(std::span<const std::uint8_t> bytes,
                          std::uint64_t hash = 0xcbf29ce484222325)
{
    for (const auto byte : bytes) {
        hash = (hash ^ byte) * 0x100000001b3;
    }
    return hash;
}

std::string_view view(std::span<const std::uint8_t> bytes)
{
    return {reinterpret_cast<const char*>(bytes.data()), bytes.size()};
}

// The retained WaterResources and WaterPrefab builders isolate each family
// under a content-derived name and only substitute the two explicit paths.
constexpr auto resource_root = "pywel/"sv;
constexpr auto water_directory = "water/v1/"sv;
constexpr auto prefab_pami = "object/00_common/water/watertile_03_ice.pami"sv;
constexpr auto original_mesh = "leveldata/hda/hda_55a3878b7a6f005440.pam"sv;
constexpr std::array geometry_sources{
    original_mesh,
    "leveldata/hda/hda_55a3878b7a6f005440.pamlod"sv,
    "leveldata/hda/hda_55a3878b7a6f005440.hkx"sv,
};
constexpr auto pami_file = "surface.pami"sv;
static_assert(resource_root.size() + water_directory.size() + 16 + 1 + pami_file.size()
              == prefab_pami.size());

NasWaterResourceFamily build_family(
    std::span<const std::uint8_t> pami, std::span<const std::uint8_t> meshinfo,
    std::span<const std::uint8_t> prefab, std::size_t mesh_at, std::size_t prefab_at)
{
    char hash[17];
    const auto key = fingerprint(meshinfo, fingerprint(pami, fingerprint(prefab)));
    std::snprintf(hash, sizeof(hash), "%016llx", static_cast<unsigned long long>(key));

    std::string relative(water_directory);
    relative.append(hash).push_back('/');
    const auto folder = std::string(resource_root) + relative;
    const auto binary_folder = std::string(resource_root) + "bin__/" + relative;

    NasWaterResourceFamily family;
    family.prefab_path = folder + "surface.prefab";
    family.prefab_binary = {binary_folder + "surface.prefab", {prefab.begin(), prefab.end()}};
    family.pami.path = folder + std::string(pami_file);
    family.meshinfo = {
        binary_folder + "hda_55a3878b7a6f005440.meshinfo", {meshinfo.begin(), meshinfo.end()},
    };
    for (std::size_t i = 0; i < geometry_sources.size(); ++i) {
        const auto source = geometry_sources[i];
        family.geometry[i] = {folder + std::string(source.substr(source.rfind('/') + 1)), source};
    }

    std::string instance(view(pami));
    instance.replace(mesh_at, original_mesh.size(), family.geometry.front().path);
    family.pami.bytes.assign(instance.begin(), instance.end());
    std::copy(family.pami.path.begin(), family.pami.path.end(),
              family.prefab_binary.bytes.begin() + prefab_at);
    return family;
}

}  // namespace

std::optional<NasWaterResourceFamilies> prepare_nas_water_resource_families(
    std::span<const std::uint8_t> pami, std::span<const std::uint8_t> meshinfo,
    std::span<const std::uint8_t> prefab)
{
    const auto prefab_fingerprint = fingerprint(prefab);
    const bool known_prefab = (prefab.size() == 1877 && prefab_fingerprint == 0x7ab384714fba539f)
        || (prefab.size() == 1836 && prefab_fingerprint == 0x4704ffc7714c4aa5);
    if (pami.size() != 951 || fingerprint(pami) != 0x05f587f0d403e113
        || meshinfo.size() != 3983 || fingerprint(meshinfo) != 0xc31139d8186d025f
        || !known_prefab) {
        return std::nullopt;
    }

    const auto prefab_view = view(prefab);
    const auto prefab_at = prefab_view.find(prefab_pami);
    if (prefab_at == std::string_view::npos || prefab_at < sizeof(std::uint32_t)
        || native_bytes::value_at<std::uint32_t>(prefab, prefab_at - sizeof(std::uint32_t))
            != prefab_pami.size()
        || prefab_view.find(prefab_pami, prefab_at + 1) != std::string_view::npos) {
        return std::nullopt;
    }

    const auto surface = view(pami);
    const auto start = surface.find(water_material);
    const auto end = surface.find(end_material, start);
    const auto liquid_mesh = surface.find(original_mesh);
    const auto physics = view(meshinfo);
    const auto material = physics.find(water_physics);
    const auto trigger = physics.find(fluid_trigger);
    if (start == std::string_view::npos || end == std::string_view::npos
        || liquid_mesh == std::string_view::npos
        || material == std::string_view::npos || trigger == std::string_view::npos
        || physics.substr(group_offset, 4) != "\x08\0\0\0"sv) {
        return std::nullopt;
    }

    std::vector<std::uint8_t> firm(meshinfo.begin(), meshinfo.end());
    std::copy(solid_physics.begin(), solid_physics.end(), firm.begin() + material);
    std::copy(frozen_trigger.begin(), frozen_trigger.end(), firm.begin() + trigger);
    firm[group_offset] = 0;

    const auto make_ice = [&](std::string_view ice_material, std::span<const std::uint8_t> collision) {
        const auto body = start + water_material.size();
        std::string frozen(surface);
        frozen.replace(body, end - body, ice_material);
        const auto mesh = frozen.find(original_mesh);
        return build_family({reinterpret_cast<const std::uint8_t*>(frozen.data()), frozen.size()},
                            collision, prefab, mesh, prefab_at);
    };
    NasWaterResourceFamilies families{
        build_family(pami, meshinfo, prefab, liquid_mesh, prefab_at),
        make_ice(translucent_ice_material(false), meshinfo),
        make_ice(translucent_ice_material(true), firm),
        make_ice(solid_water_material, firm),
    };
    for (auto family = families.begin(); family != families.end(); ++family) {
        if (std::any_of(families.begin(), family, [&](const auto& previous) {
                return previous.pami.path == family->pami.path;
            })) {
            return std::nullopt;
        }
    }
    return families;
}

}  // namespace pywel
