#include "nas_water_assets.hpp"

#include <cstdio>
#include <fstream>
#include <iterator>
#include <set>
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
    if (argc != 8) {
        std::fputs("Expected native PAMI, meshinfo and prefab, then retained Thin, Thick and Solid PAMI and Firm meshinfo.\n", stderr);
        return 2;
    }

    const auto liquid_pami = read_file(argv[1]);
    const auto liquid_info = read_file(argv[2]);
    const auto prefab = read_file(argv[3]);
    const auto thin = read_file(argv[4]);
    const auto thick = read_file(argv[5]);
    const auto solid = read_file(argv[6]);
    const auto firm = read_file(argv[7]);
    const auto families = pywel::prepare_nas_water_resource_families(liquid_pami, liquid_info, prefab);
    const auto repeated = pywel::prepare_nas_water_resource_families(liquid_pami, liquid_info, prefab);
    if (!families || !repeated
        || !matches_family((*families)[0], liquid_pami, liquid_info, prefab)
        || !matches_family((*families)[1], thin, liquid_info, prefab)
        || !matches_family((*families)[2], thick, firm, prefab)
        || !matches_family((*families)[3], solid, firm, prefab)) {
        std::fputs("The families differed from the retained references.\n", stderr);
        return 1;
    }
    std::set<std::string> names;
    for (std::size_t mode = 0; mode < families->size(); ++mode) {
        const auto& family = (*families)[mode];
        if (!names.insert(family.pami.path).second
            || family.pami.path != (*repeated)[mode].pami.path) {
            std::fputs("A private family cache key was reused or unstable.\n", stderr);
            return 1;
        }
    }

    auto changed_pami = liquid_pami;
    auto changed_info = liquid_info;
    auto changed_prefab = prefab;
    changed_pami.back() ^= 1;
    changed_info.back() ^= 1;
    changed_prefab.back() ^= 1;
    if (pywel::prepare_nas_water_resource_families(liquid_pami, liquid_info, changed_prefab)
        || pywel::prepare_nas_water_resource_families(liquid_pami, liquid_info, {})
        || pywel::prepare_nas_water_resource_families(changed_pami, liquid_info, prefab)
        || pywel::prepare_nas_water_resource_families(liquid_pami, changed_info, prefab)
        || pywel::prepare_nas_water_resource_families({}, liquid_info, prefab)
        || pywel::prepare_nas_water_resource_families(liquid_pami, {}, prefab)
        || pywel::prepare_nas_water_resource_families(thin, liquid_info, prefab)
        || pywel::prepare_nas_water_resource_families(solid, firm, prefab)) {
        std::fputs("The builder admitted altered or previously transformed inputs.\n", stderr);
        return 1;
    }

    std::puts("Verified four Nas River resource families against retained references.");
    return 0;
}
