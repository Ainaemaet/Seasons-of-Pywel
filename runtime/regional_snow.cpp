#include "regional_snow.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>

namespace pywel {
namespace {

constexpr std::array<std::uint8_t, 8> magic{'S','N','O','W','M','A','P','1'};
constexpr std::size_t header = 16;
bool valid_time(double value) { return std::isfinite(value) && value >= 0; }
bool unit(float value) { return value >= 0 && value <= 1; }
bool high(float value) { return value >= -50 && value <= 50; }

struct Rates { double build, keep, melt; };
std::optional<Rates> rates(SnowPace pace) {
    switch (pace) {
    case SnowPace::slow:   return Rates{1.5, 2, 2};
    case SnowPace::normal: return Rates{1, 1, 1};
    case SnowPace::fast:   return Rates{0.7, 0.5, 0.5};
    }
    return {};
}

std::uint8_t encode(float fraction) {
    return static_cast<std::uint8_t>(fraction * 255.0f + 0.5f);
}

std::optional<double> snapshot_hour(std::span<const std::uint8_t> map) {
    if (map.size() != header + 2 * climate_texels || !std::equal(magic.begin(), magic.end(), map.begin()))
        return {};
    std::uint64_t raw = 0;
    for (unsigned i = 0; i < 8; ++i) raw |= std::uint64_t{map[8 + i]} << (8 * i);
    const auto hour = std::bit_cast<double>(raw);
    return valid_time(hour) ? std::optional{hour} : std::nullopt;
}

}  // namespace

RegionalSnow::RegionalSnow(double hour, double dry)
    : hour_(hour), dry_(dry), cells_(climate_texels, SnowLayers{}) {}

std::optional<RegionalSnow> RegionalSnow::start(double hour, double dry) {
    if (!valid_time(hour) || !valid_time(dry)) return {};
    return RegionalSnow(hour, dry);
}

std::optional<RegionalSnow> RegionalSnow::restore(std::span<const std::uint8_t> map,
    double expected_hour, double dry_hours) {
    if (snapshot_hour(map) != expected_hour) return {};
    auto history = start(expected_hour, dry_hours);
    if (history) {
        for (std::size_t i = 0; i < climate_texels; ++i)
            history->cells_[i] = {map[header+i] / 255.0f, map[header+climate_texels+i] / 255.0f};
    }
    return history;
}

std::optional<RegionalSnow> RegionalSnow::start(FieldClockInstant time, double dry_hours) {
    auto history = start(time.game_hour(), dry_hours);
    if (history) history->field_time_ = time;
    return history;
}

std::optional<RegionalSnow> RegionalSnow::restore(std::span<const std::uint8_t> map,
    FieldClockInstant time, double dry_hours) {
    const auto saved = snapshot_hour(map);
    // The legacy writer stored a floating-point hour. Compare at the native
    // clock's millisecond precision, then use the observed clock as the cursor.
    if (!saved || std::abs(*saved - time.game_hour()) > 1.0 / 3600000.0
        || static_cast<std::uint64_t>(std::llround(*saved * 3600000.0)) != time.milliseconds()) return {};
    auto history = restore(map, *saved, dry_hours);
    if (history) {
        history->hour_ = time.game_hour();
        history->field_time_ = time;
    }
    return history;
}

std::vector<std::uint8_t> RegionalSnow::snapshot() const {
    std::vector<std::uint8_t> bytes(header + 2 * climate_texels);
    std::copy(magic.begin(), magic.end(), bytes.begin());
    const auto raw = std::bit_cast<std::uint64_t>(hour_);
    for (unsigned i = 0; i < 8; ++i) bytes[8+i] = static_cast<std::uint8_t>(raw >> (8*i));
    for (std::size_t i = 0; i < cells_.size(); ++i) {
        bytes[header+i] = encode(cells_[i].depth);
        bytes[header+climate_texels+i] = encode(cells_[i].ground_cover);
    }
    return bytes;
}

bool RegionalSnow::advance(double from, double to, std::span<const float> highs,
    float precipitation, SnowPace pace) {
    if (field_time_ || from != hour_ || !valid_time(to) || to < from) return false;
    return apply(to, to - from, highs, precipitation, pace);
}

bool RegionalSnow::advance(FieldClockInstant from, FieldClockInstant to, std::optional<SnowWeatherInterval> weather) {
    if (field_time_ != from || to.field() != from.field() || to.milliseconds() < from.milliseconds()) return false;
    if (to == from) return true; // Paused or duplicate frame: no grid work.
    if (weather) {
        const double hours = static_cast<double>(to.milliseconds() - from.milliseconds()) / 3600000.0;
        if (!apply(to.game_hour(), hours, weather->local_highs, weather->precipitation, weather->pace)) return false;
    } else {
        dry_ = 0;
        hour_ = to.game_hour();
    }
    field_time_ = to;
    return true;
}

bool RegionalSnow::apply(double to, double hours, std::span<const float> highs, float precipitation, SnowPace pace) {
    const auto speed = rates(pace);
    if (!unit(precipitation) || !speed
        || highs.size() != cells_.size() || !std::all_of(highs.begin(), highs.end(), high)) return false;
    if (hours == 0) return true;
    const bool storm = precipitation > 0.05f;
    const double next_dry = storm ? 0 : dry_ + hours;
    if (!valid_time(next_dry)) return false;
    const double settling_hours = storm ? 0 : std::clamp(next_dry - 5 * speed->keep, 0.0, hours);
    const double build = hours / speed->build * std::max(0.4f, precipitation);
    for (std::size_t i = 0; i < highs.size(); ++i) {
        const float temp = highs[i];
        auto& cell = cells_[i];
        double depth, cover;
        if (storm && temp < 3) {
            const double amount = build * (temp < 0 ? 1.0 : 0.5);
            depth = amount / 5;
            cover = amount / 2;
        } else {
            const double melt = temp > 0 ? hours * std::min(4.0f, temp / 4) : settling_hours * 0.2;
            depth = -melt / (10 * speed->melt);
            cover = -melt / (24 * speed->melt);
        }
        cell.depth = static_cast<float>(std::clamp(cell.depth + depth, 0.0, 1.0));
        cell.ground_cover = static_cast<float>(std::clamp(cell.ground_cover + cover, 0.0, 1.0));
    }
    dry_ = next_dry;
    hour_ = to;
    return true;
}

std::optional<SnowLayers> regional_snow_cover(SnowLayers pack, RegionClimate region,
    bool winter, float winter_reference_high_c, std::uint8_t cap) noexcept {
    if (region != RegionClimate::temperate || !unit(pack.depth) || !unit(pack.ground_cover)
        || !high(winter_reference_high_c) || cap > 100) return {};
    const float depth = winter && winter_reference_high_c < 6 * pack.depth
        ? pack.depth * cap / 100.0f : 0.0f;
    return SnowLayers{depth, pack.ground_cover};
}

bool SnowRenderTemperatures::valid() const noexcept {
    return high(cover_start) && high(cover_full) && high(depth_start) && high(depth_full)
        && depth_full < depth_start && depth_start <= cover_full && cover_full < cover_start;
}

std::optional<std::vector<std::uint8_t>> regional_snow_texture(
    std::span<const std::uint8_t> stock, const RegionalSnow& history,
    std::span<const RegionClimate> regions, std::span<const std::uint8_t> limits,
    std::span<const float> reference, bool winter, SnowRenderTemperatures t) {
    if (history.layers().size() != climate_texels || regions.size() != climate_texels
        || limits.size() != climate_texels || reference.size() != climate_texels
        || !t.valid() || !valid_climate_dds(stock)) return {};
    // Full cover and the start of depth can share a threshold. Rounding the
    // target to the nearest DDS byte must not cool a shallow cell into depth.
    const auto shallow_floor = static_cast<std::uint8_t>(std::ceil((t.depth_start + 50.0) * 255.0 / 100.0));
    std::vector<std::uint8_t> dds(stock.begin(), stock.end());
    for (std::size_t i = 0; i < climate_texels; ++i) {
        const auto snow = regional_snow_cover(history.layers()[i], regions[i], winter, reference[i], limits[i]);
        if (!snow) continue;
        const bool deep = snow->depth > 1.0f / 255;
        if (!deep && snow->ground_cover == 0) continue;
        const auto target = deep
            ? std::lerp(t.depth_start, t.depth_full, snow->depth) - 0.5f
            : std::lerp(t.cover_start, t.cover_full, snow->ground_cover);
        const std::size_t row = climate_side - 1 - i / climate_side;
        auto& display = dds[128 + 4 * (row * climate_side + i % climate_side)];
        const auto encoded = encode(std::clamp((target + 50.0f) / 100.0f, 0.0f, 1.0f));
        display = std::min(display, deep ? encoded : std::max(shallow_floor, encoded));
    }
    return dds;
}

std::optional<ClimateTransfer> RegionalSnow::prepare_transfer(FieldClockInstant time,
    std::span<const std::uint8_t> stock, const ClimateUploadObservation& original,
    std::span<const RegionClimate> regions, std::span<const std::uint8_t> limits,
    std::span<const float> reference, bool winter, SnowRenderTemperatures thresholds) const {
    if (field_time_ != time) return {};
    const auto dds = regional_snow_texture(stock, *this, regions, limits, reference, winter, thresholds);
    if (!dds) return {};
    return prepare_climate_transfer(stock, *dds, original);
}
}  // namespace pywel
