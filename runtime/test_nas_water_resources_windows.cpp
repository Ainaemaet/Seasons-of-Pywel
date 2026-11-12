#include "nas_water_assets.hpp"
#include "nas_water_resources_windows.hpp"

#include <algorithm>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <set>

namespace {

std::vector<std::uint8_t> read_bytes(const std::filesystem::path& path)
{
    std::ifstream file(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(file), {}};
}

bool verify_family(const pywel::NasWaterResources& catalog,
                   const pywel::NasWaterResourceFamily& family, std::set<std::string>& files)
{
    for (const auto* payload : {&family.pami, &family.meshinfo, &family.prefab_binary}) {
        const auto* resource = catalog.resolve(payload->path);
        if (!resource || resource->native_alias || resource->bytes != payload->bytes.size()
            || !files.insert(resource->path).second || read_bytes(resource->path) != payload->bytes) {
            return false;
        }
        std::string windows_path = "\\" + payload->path;
        std::ranges::transform(windows_path, windows_path.begin(), [](char c) {
            if (c == '/') {
                return '\\';
            }
            return c >= 'a' && c <= 'z' ? static_cast<char>(c - ('a' - 'A')) : c;
        });
        if (catalog.resolve(windows_path) != resource) {
            return false;
        }
    }
    for (const auto& alias : family.geometry) {
        const auto* resource = catalog.resolve(alias.path);
        if (!resource || !resource->native_alias || resource->bytes != 0
            || resource->path != alias.source || catalog.resolve(alias.source)) {
            return false;
        }
    }
    return catalog.resolve(family.prefab_path) == nullptr;
}

}  // namespace

int main(int argc, char** argv)
{
    if (argc != 5) {
        std::fputs("Expected a fresh absolute scratch cache, native PAMI, meshinfo and prefab.\n", stderr);
        return 2;
    }
    const std::filesystem::path cache(argv[1]);
    if (std::filesystem::exists(cache)) {
        std::fputs("The scratch cache already exists.\n", stderr);
        return 2;
    }

    const auto pami = read_bytes(argv[2]);
    const auto meshinfo = read_bytes(argv[3]);
    const auto prefab = read_bytes(argv[4]);
    auto invalid = prefab;
    if (invalid.empty()) {
        return 2;
    }
    invalid.back() ^= 1;
    if (pywel::NasWaterResources::prepare(cache, pami, meshinfo, invalid) || std::filesystem::exists(cache)) {
        return 1;
    }

    const auto pair = pywel::prepare_nas_water_resource_pair(pami, meshinfo, prefab);
    const auto catalog = pywel::NasWaterResources::prepare(cache, pami, meshinfo, prefab);
    std::set<std::string> files;
    if (!pair || !catalog || catalog->liquid_prefab() != pair->liquid.prefab_path
        || catalog->solid_prefab() != pair->solid.prefab_path || catalog->resolve("")
        || catalog->resolve("pywel/water/v1/../surface.pami")
        || !verify_family(*catalog, pair->liquid, files) || !verify_family(*catalog, pair->solid, files)) {
        return 1;
    }

    const auto* liquid = catalog->pami_family(0);
    const auto* solid = catalog->pami_family(3);
    if (!liquid || !solid || catalog->pami_family(2) || !catalog->contains(*liquid)
        || !catalog->contains(*solid) || liquid->parent != pair->liquid.pami.path
        || solid->parent != pair->solid.pami.path || liquid->child != pair->liquid.geometry.front().path
        || solid->child != pair->solid.geometry.front().path) {
        return 1;
    }
    auto crossed = *solid;
    crossed.child = liquid->child;
    if (catalog->contains(crossed)) {
        return 1;
    }

    const auto repeated = pywel::NasWaterResources::prepare(cache, pami, meshinfo, prefab);
    std::set<std::string> repeated_files;
    if (!repeated || !verify_family(*repeated, pair->liquid, repeated_files)
        || !verify_family(*repeated, pair->solid, repeated_files) || repeated_files != files
        || std::distance(std::filesystem::directory_iterator(cache), std::filesystem::directory_iterator{}) != 6) {
        return 1;
    }

    // Corrupt one file in the fresh test cache and verify the next attempt
    // withholds the complete catalog and leaves the existing file intact.
    const auto damaged = catalog->resolve(pair->solid.prefab_binary.path)->path;
    {
        std::ofstream file(damaged, std::ios::binary | std::ios::trunc);
        file.put('!');
        if (!file) {
            return 2;
        }
    }
    if (pywel::NasWaterResources::prepare(cache, pami, meshinfo, prefab)
        || read_bytes(damaged) != std::vector<std::uint8_t>{'!'}) {
        return 1;
    }

    std::puts("Verified atomic catalog publication, exact loose files, aliases, retry and corruption refusal.");
    return 0;
}
