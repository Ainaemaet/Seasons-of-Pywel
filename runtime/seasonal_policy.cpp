#include "seasonal_policy.hpp"

#include <algorithm>
#include <cmath>

namespace pywel {

std::optional<float> compose_day_high(
    const SeasonReading& calendar, const RegionalTemperature& inputs) noexcept
{
    if (!(inputs.authored_high_c >= -50.0f && inputs.authored_high_c <= 50.0f)) {
        return std::nullopt;
    }
    if (inputs.climate == RegionClimate::native_permanent_cold) {
        return inputs.authored_high_c;
    }
    if ((inputs.climate != RegionClimate::temperate && inputs.climate != RegionClimate::arid)
            || !std::isfinite(calendar.temperature_shift_c) || !std::isfinite(inputs.regional_adjustment_c)
            || !std::isfinite(inputs.cold_wave_c) || inputs.cold_wave_c > 0.0f
            || !(inputs.deep_snow_cooling_c >= 0.0f && inputs.deep_snow_cooling_c <= 6.0f)) {
        return std::nullopt;
    }

    const bool winter = calendar.season == Season::winter;
    const bool desert_winter = winter && inputs.climate == RegionClimate::arid;
    const float shift = desert_winter ? summer_temperature_shift_c : calendar.temperature_shift_c;
    const float snow_cooling = winter && !desert_winter ? inputs.deep_snow_cooling_c : 0.0f;
    const double high = static_cast<double>(inputs.authored_high_c) + static_cast<double>(shift)
        + static_cast<double>(inputs.regional_adjustment_c) + static_cast<double>(inputs.cold_wave_c)
        - static_cast<double>(snow_cooling);
    return static_cast<float>(std::clamp(high, -50.0, 50.0));
}

std::optional<IceCover> choose_auto_ice(
    Season season, WaterKind kind, std::optional<float> high_c, std::optional<float> depth_m) noexcept
{
    if (kind == WaterKind::sea) {
        return IceCover::open;
    }
    if (kind == WaterKind::unknown) {
        return std::nullopt;
    }
    if (season != Season::winter) {
        return IceCover::open;
    }
    if (!high_c || !std::isfinite(*high_c)) {
        return std::nullopt;
    }

    struct Thresholds { float thin, thick, solid; };
    Thresholds limits{};
    switch (kind) {
    case WaterKind::lake_or_pond:
        limits = depth_m && *depth_m > 0.0f && *depth_m < 1.0f
            ? Thresholds{0.0f, -6.0f, -14.0f} : Thresholds{-2.0f, -8.0f, -16.0f};
        break;
    case WaterKind::river:
        limits = {-6.0f, -12.0f, -20.0f};
        break;
    case WaterKind::swamp:
        limits = {-4.0f, -10.0f, -18.0f};
        break;
    default:
        return std::nullopt;
    }
    if (*high_c <= limits.solid) {
        return IceCover::solid;
    }
    if (*high_c <= limits.thick) {
        return IceCover::thick;
    }
    if (*high_c <= limits.thin) {
        return IceCover::thin;
    }
    return IceCover::open;
}

std::optional<std::vector<std::optional<IceCover>>> choose_connected_auto_ice(
    Season season, std::span<const WaterSite> sites, std::span<const WaterContact> contacts)
{
    struct Group {
        std::size_t parent;
        std::size_t size;
        double sum;
    };
    const auto has_high = [](const WaterSite& site) {
        return site.high_c && std::isfinite(*site.high_c);
    };

    std::vector<Group> groups;
    groups.reserve(sites.size());
    for (const auto& site : sites) {
        groups.push_back({groups.size(), 1, has_high(site) ? static_cast<double>(*site.high_c) : 0.0});
    }
    const auto root = [&groups](std::size_t site) {
        while (groups[site].parent != site) {
            groups[site].parent = groups[groups[site].parent].parent;
            site = groups[site].parent;
        }
        return site;
    };

    for (const auto& contact : contacts) {
        if (contact.first >= sites.size() || contact.second >= sites.size()) {
            return std::nullopt;
        }
        const auto& a = sites[contact.first];
        const auto& b = sites[contact.second];
        if (a.kind != b.kind || !has_high(a) || !has_high(b)) {
            continue;
        }
        if (a.kind != WaterKind::lake_or_pond) {
            const bool flowing = a.kind == WaterKind::river || a.kind == WaterKind::swamp;
            if (!flowing || std::abs(*a.high_c - *b.high_c) > 8.0f) {
                continue;
            }
        }

        auto first = root(contact.first);
        auto second = root(contact.second);
        if (first == second) {
            continue;
        }
        if (groups[first].size < groups[second].size) {
            std::swap(first, second);
        }
        groups[second].parent = first;
        groups[first].size += groups[second].size;
        groups[first].sum += groups[second].sum;
    }

    std::vector<std::optional<IceCover>> cover;
    cover.reserve(sites.size());
    for (std::size_t i = 0; i < sites.size(); ++i) {
        const auto& site = sites[i];
        const auto& group = groups[root(i)];
        const auto high = has_high(site)
            ? std::optional{static_cast<float>(group.sum / static_cast<double>(group.size))}
            : std::nullopt;
        cover.push_back(choose_auto_ice(season, site.kind, high, site.depth_m));
    }
    return cover;
}

}  // namespace pywel
