#include "climate_grid.hpp"
#include "seasonal_policy.hpp"

#include <cmath>
#include <fstream>
#include <iostream>
#include <limits>
#include <stdexcept>

namespace {

using pywel::IceCover;
using pywel::RegionClimate;
using pywel::Season;
using pywel::WaterKind;
using pywel::choose_auto_ice;
using pywel::compose_day_high;

void require(bool condition, const char* message)
{
    if (!condition) {
        throw std::runtime_error(message);
    }
}

float sample_bank(const char* path)
{
    std::ifstream input(path, std::ios::binary | std::ios::ate);
    if (!input || input.tellg() != static_cast<std::streamoff>(pywel::climate_dds_bytes)) {
        throw std::runtime_error("missing or wrong-sized native climate fixture");
    }
    std::vector<std::uint8_t> bytes(pywel::climate_dds_bytes);
    input.seekg(0);
    if (!input.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()))) {
        throw std::runtime_error("could not read native climate fixture");
    }
    const auto words = pywel::decode_climate_grid(bytes);
    require(words.has_value(), "could not decode native climate fixture");
    const auto high = pywel::sample_climate_day_high(*words, -10141, -4437);
    require(high && std::abs(*high - 25.2864f) < 0.0001f, "wrong Nas River fixture");
    return *high;
}

void check_regional_high(float bank)
{
    pywel::CalendarSettings settings;
    settings.fixed_season = Season::winter;
    const auto winter = pywel::read_calendar(settings, std::nullopt);
    require(winter.has_value(), "fixed winter unavailable");
    const auto plain = compose_day_high(*winter, {bank, RegionClimate::temperate, -1.0f});
    require(plain && std::abs(*plain - 0.2864f) < 0.0001f, "wrong Hernand winter high");
    const auto covered = compose_day_high(*winter, {bank, RegionClimate::temperate, -1.0f, 0.0f, 6.0f});
    require(covered && std::abs(*covered - (-5.7136f)) < 0.0001f, "wrong eligible snow cooling");
    require(choose_auto_ice(Season::winter, WaterKind::river, covered) == IceCover::open,
            "snow-cover temperature alone should not freeze a river");
    const auto cold_wave = compose_day_high(*winter, {bank, RegionClimate::temperate, -1.0f, -1.0f, 6.0f});
    require(choose_auto_ice(Season::winter, WaterKind::river, cold_wave) == IceCover::thin,
            "qualified cold wave should cross the river threshold");
    require(compose_day_high(*winter, {28.0f, RegionClimate::arid, 0.0f, 0.0f, 6.0f}) == 32.0f,
            "winter desert should use the summer shift");
    require(compose_day_high(*winter, {-18.0f, RegionClimate::native_permanent_cold,
                                      -4.0f, -2.0f, 6.0f}) == -18.0f,
            "native permanent cold should be preserved");
    require(compose_day_high(*winter, {-40.0f, RegionClimate::temperate, -1.0f}) == -50.0f, "lower range was not saturated");
    require(!compose_day_high(*winter, {bank, RegionClimate::temperate, 0.0f, 0.0f, 6.1f}), "invalid snow cooling accepted");
    require(!compose_day_high(*winter, {bank, RegionClimate::temperate, 0.0f, 1.0f}), "positive cold wave accepted");
    require(!compose_day_high(*winter, {std::numeric_limits<float>::quiet_NaN(), RegionClimate::temperate}),
            "invalid native temperature accepted");
    require(!compose_day_high(*winter, {bank, RegionClimate::unknown}), "unclassified region accepted");
    settings.fixed_season = Season::summer;
    const auto summer = pywel::read_calendar(settings, std::nullopt);
    require(summer && compose_day_high(*summer, {49.0f, RegionClimate::temperate, 0.0f, 0.0f, 6.0f}) == 50.0f,
            "winter snow cooling should not carry into summer temperature");
    std::cout << "Nas River offline native, winter, and winter with eligible snow cooling "
              << bank << ", " << *plain << ", " << *covered << " C\n";
}

void check_auto_ice()
{
    struct WaterCase {
        WaterKind kind;
        std::optional<float> depth;
        float thin, thick, solid;
    };
    const WaterCase cases[]{
        {WaterKind::lake_or_pond, std::nullopt, -2, -8, -16},
        {WaterKind::lake_or_pond, 0.0f, -2, -8, -16},
        {WaterKind::lake_or_pond, 1.0f, -2, -8, -16},
        {WaterKind::lake_or_pond, 0.5f, 0, -6, -14},
        {WaterKind::river, 0.5f, -6, -12, -20},
        {WaterKind::swamp, 0.5f, -4, -10, -18},
    };
    for (const auto& test : cases) {
        const auto cover = [&](float high) {
            return choose_auto_ice(Season::winter, test.kind, high, test.depth);
        };
        require(cover(test.thin + 0.01f) == IceCover::open, "liquid threshold incorrect");
        require(cover(test.thin) == IceCover::thin, "thin threshold is not inclusive");
        require(cover(test.thick + 0.01f) == IceCover::thin, "warming from thick skipped thin");
        require(cover(test.thick) == IceCover::thick, "thick threshold is not inclusive");
        require(cover(test.solid + 0.01f) == IceCover::thick, "warming from solid skipped thick");
        require(cover(test.solid) == IceCover::solid, "solid threshold is not inclusive");
    }
    require(choose_auto_ice(Season::winter, WaterKind::sea, -50.0f) == IceCover::open,
            "sea must remain open in this policy");
    require(choose_auto_ice(Season::spring, WaterKind::river, -50.0f) == IceCover::open,
            "freshwater freeze variants require winter");
    require(!choose_auto_ice(Season::winter, WaterKind::unknown, -50.0f), "unknown water classified");
    require(!choose_auto_ice(Season::winter, WaterKind::river, std::nullopt), "missing high classified");
    require(!choose_auto_ice(Season::winter, WaterKind::river, std::numeric_limits<float>::infinity()),
            "infinite high classified");
}

void check_connected_ice()
{
    using pywel::WaterContact;
    using pywel::WaterSite;
    using pywel::choose_connected_auto_ice;

    const WaterSite sites[]{
        {WaterKind::lake_or_pond, -19.0f, std::nullopt},
        {WaterKind::lake_or_pond, 3.0f, 0.5f},
        {WaterKind::river, -18.0f, std::nullopt},
        {WaterKind::river, -10.0f, std::nullopt},
        {WaterKind::river, -2.0f, std::nullopt},
        {WaterKind::river, 6.01f, std::nullopt},
        {WaterKind::sea, -40.0f, std::nullopt},
        {WaterKind::swamp, -16.0f, std::nullopt},
        {WaterKind::swamp, -7.99f, std::nullopt},
        {WaterKind::lake_or_pond, std::nullopt, std::nullopt},
        {WaterKind::lake_or_pond, 5.0f, std::nullopt},
        {WaterKind::unknown, -30.0f, std::nullopt},
    };
    const WaterContact contacts[]{
        {0, 1}, {1, 2}, {2, 3}, {3, 4}, {4, 5}, {4, 6},
        {7, 8}, {1, 9}, {9, 10}, {10, 10}, {3, 2}, {2, 11},
    };
    const auto winter = choose_connected_auto_ice(Season::winter, sites, contacts);
    const std::vector<std::optional<IceCover>> expected{
        IceCover::thick, IceCover::thick, IceCover::thin, IceCover::thin, IceCover::thin,
        IceCover::open, IceCover::open, IceCover::thick, IceCover::thin,
        std::nullopt, IceCover::open, std::nullopt,
    };
    require(winter == expected, "connected winter bodies used the wrong climate group");

    const WaterContact reordered[]{
        {9, 10}, {1, 9}, {2, 11}, {10, 10}, {4, 5}, {1, 2}, {8, 7},
        {6, 4}, {4, 3}, {2, 3}, {3, 2}, {1, 0},
    };
    require(choose_connected_auto_ice(Season::winter, sites, reordered) == winter,
            "contact ordering or duplicates changed ice cover");
    const auto spring = choose_connected_auto_ice(Season::spring, sites, contacts);
    require(spring && (*spring)[2] == IceCover::open && (*spring)[11] == std::nullopt,
            "spring should thaw known bodies and leave unknown ones alone");
    const WaterContact invalid[]{{0, std::size(sites)}};
    require(!choose_connected_auto_ice(Season::winter, sites, invalid), "bad contact accepted");
    const auto empty = choose_connected_auto_ice(Season::winter, {}, {});
    require(empty && empty->empty(), "empty world snapshot rejected");
}

}  // namespace

int main(int argc, char** argv)
try {
    if (argc != 2) {
        std::cerr << "Usage: test-seasonal-policy <native climate fixture DDS>\n";
        return 2;
    }
    check_regional_high(sample_bank(argv[1]));
    check_auto_ice();
    check_connected_ice();
    std::cout << "Verified 12 regional climate outcomes, 41 Auto ice cases and 5 connected-world cases\n";
}
catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
