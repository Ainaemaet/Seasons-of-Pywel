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

}  // namespace pywel
