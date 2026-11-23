#include "nas_water_assets.hpp"
#include "nas_water_resources_windows.hpp"
#include "nas_water_startup_windows.hpp"
#include "climate_grid.hpp"
#include "native_season_sampler.hpp"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <utility>

namespace {

std::vector<std::uint8_t> read(const std::filesystem::path& path)
{
    std::ifstream file{std::filesystem::path(path), std::ios::binary};
    return {std::istreambuf_iterator<char>(file), {}};
}

bool winter = false;
bool requested_winter() noexcept { return winter; }

bool check_ice(const pywel::NasWaterArchiveInputs& inputs, const std::filesystem::path& cache)
{
    using namespace pywel;
    const auto prepare = [&](NasWaterStartupIce ice, std::span<const std::uint8_t> climate) {
        return NasWaterResources::prepare(cache, inputs.pami, inputs.meshinfo, inputs.prefab, climate, nullptr, ice);
    };
    const auto matches = [](const NasWaterResources& catalog, IceCover expected) {
        if (catalog.startup_ice_mode() != static_cast<int>(expected)) return false;
        const auto* surface = catalog.resolve(nas_water_original_path);
        if (expected == IceCover::open) return !surface;
        const auto* family = catalog.pami_family(static_cast<int>(expected));
        return family && surface && surface == catalog.resolve(family->parent);
    };
    for (auto mode : {IceCover::open, IceCover::thin, IceCover::thick, IceCover::solid}) {
        const auto catalog = prepare(mode, {});
        if (!catalog || catalog->startup_ice_from_climate() || !matches(*catalog, mode)) return false;
    }
    CalendarSettings settings;
    for (auto season : {Season::summer, Season::winter}) {
        settings.fixed_season = season;
        const auto calendar = read_calendar(settings, std::nullopt);
        const auto grid = decode_climate_grid(inputs.climate);
        if (!calendar || !grid) return false;
        auto high = sample_climate_day_high(*grid, nas_water_authored_xz[0], nas_water_authored_xz[1]);
        if (!high || !apply_season_to_day_high(*high, *calendar, nas_water_authored_xz)) return false;
        const auto expected = season == Season::winter ? IceCover::thick : IceCover::open;
        const auto catalog = prepare(*calendar, inputs.climate);
        if (!catalog || !catalog->startup_ice_from_climate() || !matches(*catalog, expected)) return false;
        std::printf("Nas seasonal high %.2f C selects %s on the authored resource.\n",
                    static_cast<double>(*high), expected == IceCover::thick ? "Thick" : "open water");
        const auto missing = prepare(*calendar, {});
        if (!missing || missing->startup_ice_from_climate() || !matches(*missing, IceCover::open)) return false;
    }
    settings.fixed_season = Season::winter;
    const auto winter_calendar = read_calendar(settings, std::nullopt);
    if (!winter_calendar) return false;
    for (const auto& [channel, expected] : {std::pair{210, IceCover::thin}, std::pair{160, IceCover::solid}}) {
        auto climate = inputs.climate;
        for (std::size_t i = 128; i < climate.size(); i += 4) {
            climate[i] = static_cast<std::uint8_t>(channel);
        }
        const auto catalog = prepare(*winter_calendar, climate);
        if (!catalog || !catalog->startup_ice_from_climate() || !matches(*catalog, expected)) return false;
    }
    return true;
}

bool check_climate(const pywel::NasWaterArchiveInputs& inputs, const std::filesystem::path& cache,
                   const std::vector<std::uint8_t>& stock, const std::vector<std::uint8_t>& cold)
{
    if (inputs.climate != stock) return false;
    const auto catalog = pywel::NasWaterResources::prepare(cache, inputs.pami, inputs.meshinfo,
        inputs.prefab, inputs.climate, requested_winter);
    if (!catalog || catalog->entries().size() != pywel::NasWaterResources::capacity
        || catalog->last_climate_request() != -1 || catalog->resolve("other/climate_texture_1.dds")) return false;
    const auto* first = catalog->resolve("texture/climate_texture_1.dds");
    if (!first || catalog->last_climate_request() != 0 || read(first->path) != stock) return false;
    winter = true;
    const auto* second = catalog->resolve("/TEXTURE\\CLIMATE_TEXTURE_1.DDS");
    if (!second || second == first || catalog->last_climate_request() != 1 || read(second->path) != cold) return false;
    winter = false;
    if (catalog->resolve("texture/climate_texture_1.dds") != first
        || catalog->last_climate_request() != 0 || read(second->path) != cold) return false;

    constexpr float x = -10175.3945f, z = -4408.3726f;
    const auto baseline = pywel::decode_climate_grid(stock);
    if (!baseline) return false;
    const auto native = pywel::sample_climate_day_high(*baseline, x, z);
    if (!native) return false;
    for (const auto* bytes : {&stock, &cold}) {
        const auto grid = pywel::decode_climate_grid(*bytes);
        if (!grid) return false;
        const auto high = pywel::sample_climate_day_high(*grid, x, z);
        if (!high || (&cold == bytes && std::abs(*native - *high - 40.0f) > 0.01f)) return false;
        const auto read_grid = [](void*, std::uint64_t address, std::span<std::uint8_t> output) noexcept {
            std::memcpy(output.data(), reinterpret_cast<const void*>(address), output.size());
            return output.size();
        };
        const std::array<std::uintptr_t, 4> descriptor{0, 0, 0, reinterpret_cast<std::uintptr_t>(grid->data())};
        const auto restored = catalog->remove_loaded_cooling(*high, x, z,
            reinterpret_cast<std::uintptr_t>(descriptor.data()), read_grid, nullptr);
        if (std::abs(*native - restored) > 0.01f) return false;
    }
    return true;
}

}  // namespace

int wmain(int argc, wchar_t** argv)
{
    if (argc != 6 && argc != 8) {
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
    if (!catalog || catalog->entries().size() != 24) {
        return 1;
    }
    if (argc == 8) {
        if (!check_ice(*inputs, scratch / L"cache")) {
            std::fputs("Nas startup ice selection or authored resource routing differed.\n", stderr);
            return 1;
        }
        if (!check_climate(*inputs, scratch / L"cache", read(argv[6]), read(argv[7]))) {
            std::fputs("Climate archive, stock/Winter resource selection or CPU cooling differed.\n", stderr);
            return 1;
        }
        std::puts("Current archive, stock/Winter/stock lookups, captured file bytes and CPU temperature restoration passed.");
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
    std::puts("Verified exact direct archive reads and decryption, 24 prepared resources and invalid input refusal.");
    return 0;
}
