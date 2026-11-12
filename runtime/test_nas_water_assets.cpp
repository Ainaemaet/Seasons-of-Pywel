#include "nas_water_assets.hpp"

#include <algorithm>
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

}  // namespace

int main(int argc, char** argv)
{
    if (argc != 5) {
        std::fprintf(stderr, "Expected native PAMI and meshinfo followed by the original Solid pair.\n");
        return 2;
    }

    const auto liquid_pami = read_file(argv[1]);
    const auto liquid_info = read_file(argv[2]);
    const auto original_solid_pami = read_file(argv[3]);
    const auto original_solid_info = read_file(argv[4]);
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

    std::puts("The exact Nas River Solid resource pair matches the original and preserves liquid inputs.");
    return 0;
}
