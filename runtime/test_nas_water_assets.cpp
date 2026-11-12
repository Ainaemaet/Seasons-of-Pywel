#include "nas_water_assets.hpp"

#include <cstdio>
#include <fstream>
#include <iterator>
#include <stdexcept>

namespace {

std::vector<std::uint8_t> read_file(const char* path)
{
    std::ifstream input(path, std::ios::binary);
    if (!input) {
        throw std::runtime_error("Could not open the offline fixture.");
    }
    return {std::istreambuf_iterator<char>(input), {}};
}

bool matches_family(const pywel::NasWaterResourceFamily& family,
                    const std::vector<std::uint8_t>& pami,
                    const std::vector<std::uint8_t>& meshinfo,
                    const std::vector<std::uint8_t>& prefab)
{
    constexpr std::array<std::string_view, 3> sources{
        "leveldata/hda/hda_55a3878b7a6f005440.pam",
        "leveldata/hda/hda_55a3878b7a6f005440.pamlod",
        "leveldata/hda/hda_55a3878b7a6f005440.hkx",
    };
    const auto folder = family.pami.path.substr(0, family.pami.path.rfind('/') + 1);
    const auto binary = "pywel/bin__/" + folder.substr(std::string_view("pywel/").size());
    if (!folder.starts_with("pywel/water/v1/") || family.pami.path != folder + "surface.pami"
        || family.prefab_path != folder + "surface.prefab"
        || family.prefab_binary.path != binary + "surface.prefab"
        || family.meshinfo.path != binary + "hda_55a3878b7a6f005440.meshinfo"
        || family.meshinfo.bytes != meshinfo) {
        return false;
    }
    for (std::size_t i = 0; i < sources.size(); ++i) {
        const auto name = sources[i].substr(sources[i].rfind('/') + 1);
        if (family.geometry[i].source != sources[i]
            || family.geometry[i].path != folder + std::string(name)) {
            return false;
        }
    }

    std::string instance(family.pami.bytes.begin(), family.pami.bytes.end());
    const auto mesh = instance.find(family.geometry.front().path);
    if (mesh == std::string::npos) {
        return false;
    }
    instance.replace(mesh, family.geometry.front().path.size(), sources.front());

    const std::string original_prefab(prefab.begin(), prefab.end());
    std::string substituted_prefab(family.prefab_binary.bytes.begin(), family.prefab_binary.bytes.end());
    const auto at = substituted_prefab.find(family.pami.path);
    constexpr std::string_view stock_prefab_pami = "object/00_common/water/watertile_03_ice.pami";
    if (at == std::string::npos || family.pami.path.size() != stock_prefab_pami.size()) {
        return false;
    }
    substituted_prefab.replace(at, family.pami.path.size(), stock_prefab_pami);
    return instance == std::string(pami.begin(), pami.end()) && substituted_prefab == original_prefab;
}

}  // namespace

int main(int argc, char** argv)
{
    if (argc != 6) {
        std::fprintf(stderr, "Expected native PAMI and meshinfo, the original Solid pair and the native prefab.\n");
        return 2;
    }

    const auto liquid_pami = read_file(argv[1]);
    const auto liquid_info = read_file(argv[2]);
    const auto original_solid_pami = read_file(argv[3]);
    const auto original_solid_info = read_file(argv[4]);
    const auto prefab = read_file(argv[5]);
    const auto solid = pywel::prepare_nas_solid_water_assets(liquid_pami, liquid_info);
    if (!solid || solid->pami != original_solid_pami || solid->meshinfo != original_solid_info
        || liquid_pami != read_file(argv[1]) || liquid_info != read_file(argv[2])) {
        std::fprintf(stderr, "The port differed from the original pair or changed its liquid inputs.\n");
        return 1;
    }

    auto changed_pami = liquid_pami;
    auto changed_info = liquid_info;
    changed_pami.back() ^= 1;
    changed_info.back() ^= 1;
    if (pywel::prepare_nas_solid_water_assets(changed_pami, liquid_info)
        || pywel::prepare_nas_solid_water_assets(liquid_pami, changed_info)
        || pywel::prepare_nas_solid_water_assets({}, liquid_info)
        || pywel::prepare_nas_solid_water_assets(liquid_pami, {})
        || pywel::prepare_nas_solid_water_assets(solid->pami, solid->meshinfo)) {
        std::fprintf(stderr, "The port admitted an altered or already frozen resource pair.\n");
        return 1;
    }

    const auto family = pywel::prepare_nas_water_resource_pair(liquid_pami, liquid_info, prefab);
    const auto repeated = pywel::prepare_nas_water_resource_pair(liquid_pami, liquid_info, prefab);
    if (!family || !repeated
        || !matches_family(family->liquid, liquid_pami, liquid_info, prefab)
        || !matches_family(family->solid, original_solid_pami, original_solid_info, prefab)
        || family->liquid.prefab_path == family->solid.prefab_path
        || family->liquid.geometry.front().path == family->solid.geometry.front().path
        || family->liquid.pami.path != repeated->liquid.pami.path
        || family->solid.pami.path != repeated->solid.pami.path
        || prefab != read_file(argv[5])) {
        std::fprintf(stderr, "The two private families changed unrelated data or shared a cache key.\n");
        return 1;
    }

    auto changed_prefab = prefab;
    changed_prefab.back() ^= 1;
    if (pywel::prepare_nas_water_resource_pair(liquid_pami, liquid_info, changed_prefab)
        || pywel::prepare_nas_water_resource_pair(liquid_pami, liquid_info, {})
        || pywel::prepare_nas_water_resource_pair(changed_pami, liquid_info, prefab)
        || pywel::prepare_nas_water_resource_pair(liquid_pami, changed_info, prefab)) {
        std::fprintf(stderr, "The builder admitted a partially qualified family.\n");
        return 1;
    }

    std::puts("Verified paired Nas River resources, unchanged geometry aliases and distinct native cache keys.");
    return 0;
}
