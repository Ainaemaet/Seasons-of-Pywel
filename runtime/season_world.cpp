#include "season_world.hpp"

#include "climate_grid.hpp"

#include <utility>

namespace pywel {

std::optional<SeasonWorldPlan> evaluate_season_world(
    const CalendarSettings& settings, const SeasonWorldSnapshot& snapshot)
{
    if (!is_qualified_native_field(snapshot.field) || snapshot.baseline_climate.size() != climate_texels) {
        return std::nullopt;
    }
    const auto clock = decode_native_field_time(snapshot.field.registered_time);
    const auto game_day = clock ? std::optional<std::int64_t>{clock->day} : std::nullopt;
    const auto calendar = read_calendar(settings, game_day);
    if (!calendar) {
        return std::nullopt;
    }

    std::vector<WaterSite> sites;
    sites.reserve(snapshot.water.size());
    for (const auto& site : snapshot.water) {
        const auto authored = sample_climate_day_high(snapshot.baseline_climate, site.world_x, site.world_z);
        const auto high = authored ? compose_day_high(*calendar, {
            *authored, site.climate, site.regional_adjustment_c, site.cold_wave_c, site.deep_snow_cooling_c,
        }) : std::nullopt;
        sites.push_back({site.kind, high, site.depth_m});
    }
    auto water = choose_connected_auto_ice(calendar->season, sites, snapshot.contacts);
    if (!water) {
        return std::nullopt;
    }

    std::vector<std::optional<CurtainCover>> curtains;
    curtains.reserve(snapshot.upstream_feeds.size());
    for (const auto upstream : snapshot.upstream_feeds) {
        if (!upstream) {
            curtains.emplace_back(std::nullopt);
            continue;
        }
        if (*upstream >= water->size()) {
            return std::nullopt;
        }
        const auto cover = (*water)[*upstream];
        if (!cover) {
            curtains.emplace_back(std::nullopt);
            continue;
        }
        const bool frozen = *cover == IceCover::thick || *cover == IceCover::solid;
        curtains.emplace_back(frozen ? CurtainCover::frozen : CurtainCover::flowing);
    }
    return SeasonWorldPlan{*calendar, std::move(*water), std::move(curtains)};
}

}  // namespace pywel
