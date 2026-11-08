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
    const auto bank = sample_climate_day_high(climate, -10141.0f, -4437.0f);
    require(bank && *bank > 25.28f && *bank < 25.29f, "wrong native Nas River input");

    const NativeFieldIdentity identity{8, 0};
    const AuthoredWaterIdentity nas{
        WaterArchiveRoot::base, "leveldata/hda/hda_55a3878b7a6f005440.pami",
        {0x8b, 0x87, 0xa3, 0x55, 0x54, 0x00, 0x6f, 0x7a, 0x04, 0, 0, 0, 0, 0, 0, 0}
    };
    const LocatedWaterSite river{WaterKind::river, -10141.0f, -4437.0f,
                                 RegionClimate::temperate, -1.0f, -8.0f, 6.0f, std::nullopt,
                                 WaterSourceBinding{nas, nas, identity}};
    auto sites = std::array{river, river, river, river};
    sites[1].source->authored.scene_uuid[0]++;
    sites[1].source->registered = sites[1].source->authored;
    sites[2].kind = WaterKind::sea;
    sites[2].source->authored.pami_path = "leveldata/hda/hda_77b21e715f6d007020.pami";
    sites[2].source->authored.scene_uuid[0]--;
    sites[2].source->registered = sites[2].source->authored;
    sites[3].source->authored.scene_uuid[1]++;
    sites[3].source->registered = sites[3].source->authored;
    sites[3].world_x = std::numeric_limits<float>::infinity();
    const WaterContact contacts[]{{0, 1}, {1, 2}};
    const std::optional<std::size_t> feeds[]{0u, 1u, 2u, 3u, std::nullopt};
    std::array<std::uint8_t, native_field_time_bytes> field_time{};
    field_time[0] = 64;
    const NativeFieldState terminal{identity, 0x18};
    const NativeFieldCapture capture{terminal, terminal, identity, field_time};
    SeasonWorldSnapshot snapshot{capture, climate, sites, contacts, feeds};
    const CalendarSettings calendar;
    auto plan = evaluate_season_world(calendar, snapshot);
    require(plan && plan->calendar && plan->calendar->season == Season::winter && plan->calendar->day &&
            plan->calendar->day->number == 4, "world tick did not select settled winter");
    require(plan->water == std::vector<std::optional<WaterTarget>>{
                WaterTarget{IceCover::thick, 0}, WaterTarget{IceCover::thick, 0},
                WaterTarget{IceCover::open, 0}, std::nullopt},
            "river and sea did not keep distinct requests");
    require(plan->curtains == std::vector<std::optional<CurtainCover>>{
                CurtainCover::frozen, CurtainCover::frozen, CurtainCover::flowing, std::nullopt, std::nullopt},
            "upstream cover, sea feed, or unresolved feed did not propagate correctly");

    const auto require_preserved = [&](const char* message) {
        const auto unresolved = evaluate_season_world(calendar, snapshot);
        require(unresolved && !unresolved->water[0] && !unresolved->curtains[0]
                && unresolved->water[1] == WaterTarget{IceCover::thick, 0}
                && unresolved->curtains[1] == CurtainCover::frozen, message);
    };
    sites[0].source.reset();
    require_preserved("water with missing registration changed state");
    sites[0] = river;
    sites[0].source->registered_field.generation--;
    require_preserved("stale registration changed water");
    sites[0] = river;
    sites[0].source->registered.scene_uuid[0]++;
    require_preserved("another placement of the same PAMI changed water");
    sites[0] = river;
    sites[0].source->authored.scene_uuid = {};
    sites[0].source->registered.scene_uuid = {};
    require_preserved("matching empty scene UUIDs changed water");
    sites[0] = river;
    sites[0].source->registered.pami_path = sites[2].source->registered.pami_path;
    require_preserved("another PAMI changed water");
    sites[0] = river;
    sites[2].source->registered.root = WaterArchiveRoot::dlc_01;
    const auto mismatched_sea = evaluate_season_world(calendar, snapshot);
    require(mismatched_sea && !mismatched_sea->water[2] && !mismatched_sea->curtains[2]
            && mismatched_sea->water[0] == WaterTarget{IceCover::thick, 0}, "same PAMI path from another archive root matched");
    sites[2].source->registered = sites[2].source->authored;

    sites[0].cold_wave_c = -1.0f;
    sites[1].cold_wave_c = -1.0f;
    plan = evaluate_season_world(calendar, snapshot);
    require(plan && plan->water[0] == WaterTarget{IceCover::thin, 0} && plan->curtains[0] == CurtainCover::flowing,
            "thin river should leave the curtain flowing");
    field_time[0] = 91;
    plan = evaluate_season_world(calendar, snapshot);
    require(plan && plan->calendar && plan->calendar->season == Season::spring && plan->water[0] == WaterTarget{IceCover::open, 0} &&
            plan->curtains[0] == CurtainCover::flowing, "spring did not thaw the river and curtains");

    snapshot.field.registered_time = {};
    require(!evaluate_season_world(calendar, snapshot), "day mode admitted an unavailable clock");
    auto fixed = calendar;
    fixed.fixed_season = Season::winter;
    require(evaluate_season_world(fixed, snapshot).has_value(), "fixed winter incorrectly needs a clock");
    field_time[0] = 1;
    field_time[4] = 12;
    field_time[22] = 12;
    snapshot.field = capture;
    snapshot.field.normal_completion.reset();
    require(!evaluate_season_world(calendar, snapshot) && !evaluate_season_world(fixed, snapshot),
            "terminal phase without ordinary completion admitted the field");

    snapshot.field = capture;
    snapshot.field.before.transition_phase = 0x17;
    require(!evaluate_season_world(calendar, snapshot), "admitted a capture started during a transition");
    snapshot.field = capture;
    snapshot.field.after.transition_phase = 0x01;
    require(!evaluate_season_world(calendar, snapshot), "admitted a capture ended during a transition");
    snapshot.field = capture;
    snapshot.field.after.identity.generation++;
    require(!evaluate_season_world(calendar, snapshot), "admitted a reused index from a different lifetime");
    snapshot.field = capture;
    snapshot.field.normal_completion->index++;
    require(!evaluate_season_world(calendar, snapshot), "admitted completion for another index");
    snapshot.field = capture;
    snapshot.field.normal_completion->generation++;
    require(!evaluate_season_world(calendar, snapshot), "admitted completion from another lifetime");
    const NativeFieldIdentity unselected{8, 0xffff};
    snapshot.field = {{unselected, 0x18}, {unselected, 0x18}, unselected, field_time};
    require(!evaluate_season_world(calendar, snapshot), "admitted an unselected field");
    const NativeFieldIdentity unassigned{0, 0};
    snapshot.field = {{unassigned, 0x18}, {unassigned, 0x18}, unassigned, field_time};
    require(!evaluate_season_world(calendar, snapshot), "admitted a field without a lifetime identity");

    snapshot.field = capture;
    const auto day_one = evaluate_season_world(calendar, snapshot);
    require(day_one && day_one->calendar && day_one->calendar->season == Season::summer && day_one->calendar->day &&
            day_one->calendar->day->number == 1, "loaded field refused a legitimate day one");

    snapshot.field.registered_time = {};
    snapshot.baseline_climate = {};
    const WaterSettings solid{IceCover::solid, 3.0};
    const auto solid_plan = evaluate_season_world(calendar, snapshot, solid);
    require(solid_plan && !solid_plan->calendar
            && solid_plan->water[0] == WaterTarget{IceCover::solid, 3.0}
            && solid_plan->water[2] == WaterTarget{IceCover::open, 0}
            && solid_plan->curtains[0] == CurtainCover::frozen,
            "fixed solid must work without weather, keeping the sea at native level");

    const auto thin_plan = evaluate_season_world(calendar, snapshot, {IceCover::thin, -3.0});
    require(thin_plan && thin_plan->water[0] == WaterTarget{IceCover::thin, -3.0}
            && thin_plan->curtains[0] == CurtainCover::flowing,
            "fixed thin cover should preserve curtain flow");

    const auto off_plan = evaluate_season_world(calendar, snapshot, {IceCover::open, 0});
    require(off_plan && off_plan->water[0] == WaterTarget{IceCover::open, 0}
            && off_plan->curtains[0] == CurtainCover::flowing,
            "fixed off must request native height and liquid water");

    sites[0].source.reset();
    const auto unknown_plan = evaluate_season_world(calendar, snapshot, solid);
    require(unknown_plan && !unknown_plan->water[0] && !unknown_plan->curtains[0],
            "fixed ice changed an unqualified body");
    sites[0] = river;
    require(!evaluate_season_world(calendar, snapshot, {IceCover::thick, 3.01}),
            "accepted an out of range offset");
    require(!evaluate_season_world(calendar, snapshot, {IceCover::thick, std::numeric_limits<double>::quiet_NaN()}),
            "accepted a nonfinite offset");

    const WaterChangeRequest request{identity, nas, 7, *solid_plan->water[0]};
    const PreparedWaterParts ready{request, request, request, request, request, request};
    require(all_water_parts_prepared(request, ready), "refused fully prepared matching water parts");
    auto partial = ready;
    partial.fluid.reset();
    require(!all_water_parts_prepared(request, partial), "accepted a surface change without fluid readiness");
    partial = ready;
    partial.collision->target.ice = IceCover::open;
    require(!all_water_parts_prepared(request, partial), "accepted liquid collision for refrozen water");
    partial = ready;
    partial.queries->target.level_offset = 0;
    require(!all_water_parts_prepared(request, partial), "accepted a raised surface with a native-height query");
    partial = ready;
    partial.navigation->field.generation--;
    require(!all_water_parts_prepared(request, partial), "accepted a companion from another field lifetime");
    partial = ready;
    partial.effects->revision--;
    require(!all_water_parts_prepared(request, partial), "accepted an older request with the same state");
    partial = ready;
    partial.fluid->body.scene_uuid[0]++;
    require(!all_water_parts_prepared(request, partial), "accepted another placement using the same asset");

    snapshot.field = capture;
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
    std::cout << "Verified 39 world-plan and water-part checks using the native Nas River climate fixture\n";
}
catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
