#include "nas_water_assets.hpp"
#include "nas_water_resources_windows.hpp"
#include "nas_water_startup_windows.hpp"

#include <cstdio>
#include <fstream>
#include <iterator>

namespace {

std::vector<std::uint8_t> read(const wchar_t* path)
{
    std::ifstream file{std::filesystem::path(path), std::ios::binary};
    return {std::istreambuf_iterator<char>(file), {}};
}

}  // namespace

int wmain(int argc, wchar_t** argv)
{
    if (argc != 6) {
        std::fputs("Expected the game root, a fresh scratch path, and three reference assets.\n", stderr);
        return 2;
    }

    const std::filesystem::path scratch(argv[2]);
    if (!scratch.is_absolute() || !std::filesystem::create_directory(scratch)) {
        return 2;
    }
    const auto inputs = pywel::load_nas_water_inputs(argv[1]);
    if (!inputs || inputs->pami != read(argv[3]) || inputs->meshinfo != read(argv[4])
        || inputs->prefab != read(argv[5])) {
        std::fputs("The direct archive reader differed from the verified local extraction.\n", stderr);
        return 1;
    }

    // Use the real archive inputs for preparation, but write only to scratch.
    const auto catalog = pywel::NasWaterResources::prepare(scratch / L"cache",
        inputs->pami, inputs->meshinfo, inputs->prefab);
    if (!catalog || catalog->entries().size() != 12) {
        return 1;
    }

    const auto wrong = scratch / L"changed-index";
    std::filesystem::create_directories(wrong / L"0000");
    {
        std::ofstream index(wrong / L"0000" / L"0.pamt", std::ios::binary);
        index.seekp(5292534);
        index.put('\0');
        if (!index) {
            return 2;
        }
    }
    if (pywel::load_nas_water_inputs(wrong) || pywel::load_nas_water_inputs(scratch / L"missing")
        || pywel::load_nas_water_inputs(L".")
        || pywel::start_nas_water_reader(wrong) != "local archives refused"
        || std::filesystem::exists(wrong / L"PywelClimateRuntimeCache")) {
        std::fputs("A changed, missing or unqualified archive was admitted.\n", stderr);
        return 1;
    }
    std::puts("Verified exact direct archive reads and decryption, twelve prepared resources and invalid input refusal.");
    return 0;
}
