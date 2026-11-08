#include "climate_grid.hpp"
#include "season_world.hpp"

#include <array>
#include <fstream>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <utility>

namespace {

using namespace pywel;

void require(bool pass, const char* message)
{
    if (!pass) {
        throw std::runtime_error(message);
    }
}

std::vector<std::uint32_t> load_baseline(const char* path)
{
    std::ifstream input(path, std::ios::binary | std::ios::ate);
    require(input && input.tellg() == static_cast<std::streamoff>(climate_dds_bytes), "wrong climate fixture size");
    std::vector<std::uint8_t> bytes(climate_dds_bytes);
    input.seekg(0);
    require(static_cast<bool>(input.read(reinterpret_cast<char*>(bytes.data()),
                                         static_cast<std::streamsize>(bytes.size()))), "could not read climate fixture");
    auto grid = decode_climate_grid(bytes);
    require(grid.has_value(), "invalid climate fixture");
    return std::move(*grid);
}

void verify(std::span<const std::uint32_t> climate)
{
    constexpr std::uint64_t native_day = 75'600'000;
    const auto bank = sample_climate_day_high(climate, -10141.0f, -4437.0f);
    require(bank && *bank > 25.28f && *bank < 25.29f, "wrong native Nas River input");

    const LocatedWaterSite river{WaterKind::river, -10141.0f, -4437.0f,
                                 RegionClimate::temperate, -1.0f, -8.0f, 6.0f, std::nullopt};
    auto sites = std::array{river, river, river, river};
    sites[2].kind = WaterKind::sea;
    sites[3].world_x = std::numeric_limits<float>::infinity();
    const WaterContact contacts[]{{0, 1}, {1, 2}};
    const std::optional<std::size_t> feeds[]{0u, 1u, 2u, 3u, std::nullopt};
    SeasonWorldSnapshot snapshot{true, native_day * 64, climate, sites, contacts, feeds};
    const CalendarSettings calendar;
    auto plan = evaluate_season_world(calendar, snapshot);
    require(plan && plan->calendar.season == Season::winter && plan->calendar.day &&
            plan->calendar.day->number == 4, "world tick did not select settled winter");
    require(plan->water == std::vector<std::optional<IceCover>>{
                IceCover::thick, IceCover::thick, IceCover::open, std::nullopt},
            "river and sea did not keep distinct requests");
    require(plan->curtains == std::vector<std::optional<CurtainCover>>{
                CurtainCover::frozen, CurtainCover::frozen, CurtainCover::flowing, std::nullopt, std::nullopt},
            "upstream cover, sea feed, or unresolved feed did not propagate correctly");

    sites[0].cold_wave_c = -1.0f;
    sites[1].cold_wave_c = -1.0f;
    plan = evaluate_season_world(calendar, snapshot);
    require(plan && plan->water[0] == IceCover::thin && plan->curtains[0] == CurtainCover::flowing,
            "thin river should leave the curtain flowing");
    snapshot.clock_ticks = native_day * 91;
    plan = evaluate_season_world(calendar, snapshot);
    require(plan && plan->calendar.season == Season::spring && plan->water[0] == IceCover::open &&
            plan->curtains[0] == CurtainCover::flowing, "spring did not thaw the river and curtains");

    snapshot.clock_ticks = std::nullopt;
    require(!evaluate_season_world(calendar, snapshot), "day mode admitted an unavailable clock");
    auto fixed = calendar;
    fixed.fixed_season = Season::winter;
    require(evaluate_season_world(fixed, snapshot).has_value(), "fixed winter incorrectly needs a clock");
    snapshot.field_loaded = false;
    snapshot.clock_ticks = native_day + 37'800'000;
    require(!evaluate_season_world(calendar, snapshot) && !evaluate_season_world(fixed, snapshot),
            "unloaded field accepted a plausible day one or fixed profile");

    snapshot.field_loaded = true;
    snapshot.baseline_climate = {};
    require(!evaluate_season_world(fixed, snapshot), "world plan used an unavailable climate map");
    snapshot.baseline_climate = climate;
    const WaterContact invalid_contact[]{{0, sites.size()}};
    snapshot.contacts = invalid_contact;
    require(!evaluate_season_world(fixed, snapshot), "world plan accepted an invalid water contact");
    snapshot.contacts = contacts;
    const std::optional<std::size_t> invalid_feed[]{sites.size()};
    snapshot.upstream_feeds = invalid_feed;
    require(!evaluate_season_world(fixed, snapshot), "world plan accepted an invalid curtain feed");
}

}  // namespace

int main(int argc, char** argv)
try {
    if (argc != 2) {
        std::cerr << "Usage: test-season-world <native climate fixture DDS>\n";
        return 2;
    }
    verify(load_baseline(argv[1]));
    std::cout << "Verified 12 world-plan checks using the native Nas River climate fixture\n";
}
catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
